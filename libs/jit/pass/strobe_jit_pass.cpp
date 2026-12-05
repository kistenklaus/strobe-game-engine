#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DebugInfo.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalObject.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Plugins/PassPlugin.h>
#include <llvm/Support/Compiler.h>
#include <llvm/Support/ErrorHandling.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Transforms/IPO/GlobalDCE.h>
#include <llvm/Transforms/IPO/Internalize.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <llvm/Transforms/Utils/ModuleUtils.h>

#include <memory>
#include <string>

namespace {

constexpr llvm::StringLiteral descriptor_section =
    "strobe_jit_descriptors";
constexpr llvm::StringLiteral entry_section = "strobe_jit_entries";
constexpr llvm::StringLiteral bitcode_section = "strobe_jit_bitcode";

struct CapturedFunction {
  llvm::GlobalVariable *descriptor;
  llvm::Function *thunk;
  unsigned function_index;
};

llvm::Function *getDescriptorThunk(llvm::GlobalVariable &descriptor) {
  if (!descriptor.hasInitializer()) {
    return nullptr;
  }

  auto *initializer =
      llvm::dyn_cast<llvm::ConstantStruct>(descriptor.getInitializer());
  if (initializer == nullptr || initializer->getNumOperands() == 0) {
    return nullptr;
  }

  llvm::Value *native_function =
      initializer->getOperand(0)->stripPointerCastsAndAliases();
  return llvm::dyn_cast<llvm::Function>(native_function);
}

bool isStrobeJITMarker(const llvm::Constant *constant) {
  const auto *global = llvm::dyn_cast<llvm::GlobalObject>(
      constant->stripPointerCastsAndAliases());
  if (global == nullptr || !global->hasSection()) {
    return false;
  }

  return global->getSection() == descriptor_section ||
         global->getSection() == entry_section;
}

class StrobeJITPass final : public llvm::PassInfoMixin<StrobeJITPass> {
public:
  llvm::PreservedAnalyses run(llvm::Module &module,
                              llvm::ModuleAnalysisManager &) {
    llvm::SmallVector<std::string, 8> root_names;
    llvm::SmallVector<CapturedFunction, 8> captured_functions;
    llvm::DenseMap<llvm::Function *, unsigned> function_indices;

    for (llvm::GlobalVariable &global : module.globals()) {
      if (!global.hasSection() ||
          global.getSection() != descriptor_section) {
        continue;
      }

      llvm::Function *thunk = getDescriptorThunk(global);
      if (thunk == nullptr) {
        llvm::errs() << "Ignoring malformed strobe-jit descriptor: "
                     << global.getName() << '\n';
        continue;
      }

      llvm::errs() << "Found strobe-jit descriptor: " << global.getName()
                   << " -> " << thunk->getName() << '\n';

      auto function_index = function_indices.find(thunk);
      if (function_index == function_indices.end()) {
        const unsigned index = root_names.size();
        root_names.emplace_back(thunk->getName());
        function_index = function_indices.insert({thunk, index}).first;
      }

      captured_functions.push_back(
          {&global, thunk, function_index->second});
    }

    if (root_names.empty()) {
      return llvm::PreservedAnalyses::all();
    }

    std::unique_ptr<llvm::Module> extracted_module =
        llvm::CloneModule(module);
    extracted_module->setModuleIdentifier(
        module.getModuleIdentifier() + ".strobe-jit");

    // The marker lists are necessary in the original compilation module, but
    // they would keep descriptors and thunks artificially alive in the
    // extracted module. The thunks are retained explicitly below instead.
    llvm::removeFromUsedLists(*extracted_module, isStrobeJITMarker);

    // Captured functions must not inherit the lifecycle of the translation
    // unit they happen to be defined in. In particular, global constructors
    // and destructors are roots for GlobalDCE and would otherwise retain
    // unrelated mutable state from the original module.
    llvm::transformGlobalCtors(*extracted_module,
                               [](llvm::Constant *) { return nullptr; });
    llvm::transformGlobalDtors(*extracted_module,
                               [](llvm::Constant *) { return nullptr; });
    if (llvm::GlobalVariable *constructors =
            extracted_module->getNamedGlobal("llvm.global_ctors")) {
      constructors->eraseFromParent();
    }
    if (llvm::GlobalVariable *destructors =
            extracted_module->getNamedGlobal("llvm.global_dtors")) {
      destructors->eraseFromParent();
    }

    llvm::SmallPtrSet<const llvm::GlobalValue *, 8> roots;
    for (const auto &[index, root_name] : llvm::enumerate(root_names)) {
      llvm::Function *root = extracted_module->getFunction(root_name);
      if (root == nullptr) {
        llvm::errs() << "Could not find cloned strobe-jit entry: "
                     << root_name << '\n';
        continue;
      }

      root->setName("__strobe_jit_entry_" + llvm::Twine(index));
      root->setLinkage(llvm::GlobalValue::ExternalLinkage);
      root->setVisibility(llvm::GlobalValue::DefaultVisibility);
      root->setSection("");
      roots.insert(root);
    }

    for (llvm::Function &function : *extracted_module) {
      if (!function.hasFnAttribute(llvm::Attribute::OptimizeNone)) {
        continue;
      }

      function.removeFnAttr(llvm::Attribute::OptimizeNone);
      function.removeFnAttr(llvm::Attribute::NoInline);
    }

    llvm::StripDebugInfo(*extracted_module);

    llvm::LoopAnalysisManager loop_analysis_manager;
    llvm::FunctionAnalysisManager function_analysis_manager;
    llvm::CGSCCAnalysisManager cgscc_analysis_manager;
    llvm::ModuleAnalysisManager module_analysis_manager;
    llvm::PassBuilder extraction_pass_builder;

    extraction_pass_builder.registerLoopAnalyses(loop_analysis_manager);
    extraction_pass_builder.registerFunctionAnalyses(
        function_analysis_manager);
    extraction_pass_builder.registerCGSCCAnalyses(
        cgscc_analysis_manager);
    extraction_pass_builder.registerModuleAnalyses(
        module_analysis_manager);
    extraction_pass_builder.crossRegisterProxies(
        loop_analysis_manager, function_analysis_manager,
        cgscc_analysis_manager, module_analysis_manager);

    llvm::ModulePassManager extraction_pipeline;
    extraction_pipeline.addPass(llvm::InternalizePass(
        [&roots](const llvm::GlobalValue &global) {
          return roots.contains(&global);
        }));
    extraction_pipeline.addPass(llvm::GlobalDCEPass());
    extraction_pipeline.addPass(
        extraction_pass_builder.buildPerModuleDefaultPipeline(
            llvm::OptimizationLevel::O2));
    extraction_pipeline.run(*extracted_module,
                            module_analysis_manager);

    bool references_mutable_global = false;
    for (const llvm::GlobalVariable &global : extracted_module->globals()) {
      if (global.isDeclaration() || global.isConstant()) {
        continue;
      }

      module.getContext().emitError(
          "strobe-jit captured function references mutable global '" +
          global.getName() + "'");
      references_mutable_global = true;
    }
    if (references_mutable_global) {
      return llvm::PreservedAnalyses::all();
    }

    if (llvm::verifyModule(*extracted_module, &llvm::errs())) {
      llvm::errs() << "Extracted strobe-jit module is invalid\n";
      return llvm::PreservedAnalyses::all();
    }

    llvm::errs() << "\n----- extracted strobe-jit module -----\n";
    extracted_module->print(llvm::errs(), nullptr);
    llvm::errs() << "----- end extracted strobe-jit module -----\n";

    llvm::SmallVector<char, 0> bitcode;
    llvm::raw_svector_ostream bitcode_stream(bitcode);
    llvm::WriteBitcodeToFile(*extracted_module, bitcode_stream);

    llvm::LLVMContext &context = module.getContext();
    llvm::ArrayRef<uint8_t> bitcode_bytes(
        reinterpret_cast<const uint8_t *>(bitcode.data()), bitcode.size());
    llvm::Constant *bitcode_initializer =
        llvm::ConstantDataArray::get(context, bitcode_bytes);

    auto *bitcode_global = new llvm::GlobalVariable(
        module, bitcode_initializer->getType(), true,
        llvm::GlobalValue::PrivateLinkage, bitcode_initializer,
        "__strobe_jit_bitcode");
    bitcode_global->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
    bitcode_global->setSection(bitcode_section);
    bitcode_global->setAlignment(llvm::Align(1));

    llvm::Type *pointer_type = llvm::PointerType::getUnqual(context);
    llvm::IntegerType *size_type =
        module.getDataLayout().getIntPtrType(context);
    llvm::StructType *embedded_module_type =
        llvm::StructType::get(context, {pointer_type, size_type});
    llvm::Constant *embedded_module_initializer = llvm::ConstantStruct::get(
        embedded_module_type,
        {bitcode_global,
         llvm::ConstantInt::get(size_type, bitcode.size())});

    auto *embedded_module = new llvm::GlobalVariable(
        module, embedded_module_type, true,
        llvm::GlobalValue::PrivateLinkage, embedded_module_initializer,
        "__strobe_jit_module");
    embedded_module->setAlignment(
        module.getDataLayout().getABITypeAlign(embedded_module_type));

    for (const CapturedFunction &captured : captured_functions) {
      auto *old_initializer = llvm::cast<llvm::ConstantStruct>(
          captured.descriptor->getInitializer());
      auto *descriptor_type = llvm::cast<llvm::StructType>(
          old_initializer->getType());

      llvm::SmallVector<llvm::Constant *, 3> fields;
      for (const llvm::Use &operand : old_initializer->operands()) {
        fields.push_back(llvm::cast<llvm::Constant>(operand.get()));
      }

      fields[1] = embedded_module;
      auto *index_type =
          llvm::cast<llvm::IntegerType>(fields[2]->getType());
      fields[2] = llvm::ConstantInt::get(index_type,
                                         captured.function_index);
      captured.descriptor->setInitializer(
          llvm::ConstantStruct::get(descriptor_type, fields));
    }

    if (llvm::verifyModule(module, &llvm::errs())) {
      llvm::report_fatal_error(
          "Embedding strobe-jit bitcode produced an invalid module");
    }

    llvm::errs() << "Embedded " << bitcode.size()
                 << " strobe-jit bitcode bytes for "
                 << root_names.size() << " function(s)\n";

    return llvm::PreservedAnalyses::none();
  }
};

} // namespace

extern "C" LLVM_ATTRIBUTE_WEAK llvm::PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {
      LLVM_PLUGIN_API_VERSION,
      "StrobeJITPass",
      LLVM_VERSION_STRING,
      [](llvm::PassBuilder &pass_builder) {
        pass_builder.registerOptimizerLastEPCallback(
            [](llvm::ModulePassManager &module_pass_manager,
               llvm::OptimizationLevel, llvm::ThinOrFullLTOPhase) {
              module_pass_manager.addPass(StrobeJITPass{});
            });
      },
  };
}
