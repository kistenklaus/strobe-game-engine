#include "strobe/jit/module.hpp"

#include "lifecycle.hpp"

#include <lld/Common/Driver.h>
#include <tracy/Tracy.hpp>
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Linker/Linker.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/OptimizationLevel.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/Alignment.h>
#include <llvm/Support/CodeGen.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/ErrorHandling.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Support/MathExtras.h>
#include <llvm/Support/MemoryBufferRef.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/SubtargetFeature.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <llvm/Transforms/Utils/ModuleUtils.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

LLD_HAS_DRIVER(elf)

#ifdef alloca
#undef alloca
#endif

namespace strobe::jit::detail {

namespace {

[[noreturn]] void fail(const llvm::Twine &message) {
  llvm::report_fatal_error(message);
}

void validateAlignment(std::size_t alignment) {
  if (alignment == 0 || !llvm::isPowerOf2_64(alignment)) {
    fail("strobe-jit alignment must be a non-zero power of two");
  }
}

[[noreturn]] void compileFail(const llvm::Twine &message) {
  throw std::runtime_error(message.str());
}

void initializeNativeCodegen() {
  static std::once_flag initialized;
  std::call_once(initialized, [] {
    if (llvm::InitializeNativeTarget()) {
      compileFail("strobe-jit failed to initialize the native LLVM target");
    }
    if (llvm::InitializeNativeTargetAsmPrinter()) {
      compileFail(
          "strobe-jit failed to initialize the native LLVM assembly printer");
    }
    if (llvm::InitializeNativeTargetAsmParser()) {
      compileFail(
          "strobe-jit failed to initialize the native LLVM assembly parser");
    }
  });
}

std::unique_ptr<llvm::TargetMachine> createTargetMachine(llvm::Module &module) {
  initializeNativeCodegen();

  llvm::Triple triple = module.getTargetTriple();
  if (triple.getTriple().empty()) {
    triple = llvm::Triple(llvm::sys::getDefaultTargetTriple());
    module.setTargetTriple(triple);
  }

  std::string error;
  const llvm::Target *target =
      llvm::TargetRegistry::lookupTarget(triple, error);
  if (target == nullptr) {
    compileFail("strobe-jit could not find target '" + triple.getTriple() +
                "': " + error);
  }

  std::string cpu = llvm::sys::getHostCPUName().str();
  if (cpu.empty()) {
    cpu = "generic";
  }

  llvm::SubtargetFeatures features;
  for (const auto &feature : llvm::sys::getHostCPUFeatures()) {
    features.AddFeature(feature.getKey(), feature.getValue());
  }

  llvm::TargetOptions options;
  // The generated shared object has no CRT startup code to run .ctors.
  options.UseInitArray = true;
  std::unique_ptr<llvm::TargetMachine> target_machine(
      target->createTargetMachine(triple, cpu, features.getString(), options,
                                  llvm::Reloc::PIC_, std::nullopt,
                                  llvm::CodeGenOptLevel::Aggressive));
  if (target_machine == nullptr) {
    compileFail("strobe-jit could not create the native target machine");
  }

  module.setDataLayout(target_machine->createDataLayout());
  return target_machine;
}

void optimizeModule(llvm::Module &module, llvm::TargetMachine &target_machine) {
  for (llvm::Function &function : module) {
    if (function.isDeclaration()) {
      continue;
    }

    function.removeFnAttr("target-cpu");
    function.removeFnAttr("target-features");
    function.removeFnAttr("tune-cpu");
  }

  llvm::LoopAnalysisManager loop_analyses;
  llvm::FunctionAnalysisManager function_analyses;
  llvm::CGSCCAnalysisManager cgscc_analyses;
  llvm::ModuleAnalysisManager module_analyses;

  llvm::PassBuilder passes(&target_machine);
  passes.registerModuleAnalyses(module_analyses);
  passes.registerCGSCCAnalyses(cgscc_analyses);
  passes.registerFunctionAnalyses(function_analyses);
  passes.registerLoopAnalyses(loop_analyses);
  passes.crossRegisterProxies(loop_analyses, function_analyses, cgscc_analyses,
                              module_analyses);

  llvm::ModulePassManager pipeline =
      passes.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2);
  pipeline.run(module, module_analyses);
}

void emitObject(llvm::Module &module, llvm::TargetMachine &target_machine,
                int descriptor) {
  llvm::raw_fd_ostream output(descriptor, true);
  llvm::legacy::PassManager passes;
  if (target_machine.addPassesToEmitFile(passes, output, nullptr,
                                         llvm::CodeGenFileType::ObjectFile)) {
    compileFail("strobe-jit target cannot emit a native object file");
  }

  passes.run(module);
  output.flush();
  if (output.has_error()) {
    compileFail("strobe-jit failed to write the native object file: " +
                output.error().message());
  }
}

void linkSharedObject(llvm::StringRef object_path,
                      llvm::StringRef output_path) {
  const std::string object_name = object_path.str();
  const std::string output_name = output_path.str();
  std::array<const char *, 6> arguments{
      "ld.lld", "-shared",           "--build-id=none",
      "-o",     output_name.c_str(), object_name.c_str()};

  llvm::SmallString<0> standard_output;
  llvm::SmallString<0> standard_error;
  llvm::raw_svector_ostream output_stream(standard_output);
  llvm::raw_svector_ostream error_stream(standard_error);

  static std::mutex linker_mutex;
  static bool linker_can_run = true;

  int result_code = 1;
  {
    std::lock_guard lock(linker_mutex);
    if (!linker_can_run) {
      compileFail("strobe-jit cannot invoke LLD again after a previous "
                  "unrecoverable linker failure");
    }

    const std::array<lld::DriverDef, 1> drivers{
        lld::DriverDef{lld::Gnu, &lld::elf::link}};
    const lld::Result result =
        lld::lldMain(arguments, output_stream, error_stream, drivers);
    result_code = result.retCode;
    linker_can_run = result.canRunAgain;
  }

  if (result_code != 0) {
    compileFail("strobe-jit failed to link the dynamic library: " +
                error_stream.str());
  }
}

llvm::Function *createLifecycleWrapper(llvm::Module &module,
                                       llvm::Function &callback,
                                       llvm::StringRef name,
                                       llvm::GlobalValue::LinkageTypes linkage) {
  auto *type = callback.getFunctionType();
  if (type->getNumParams() != 1 || !type->getParamType(0)->isPointerTy() ||
      !type->getReturnType()->isVoidTy()) {
    fail("strobe-jit lifecycle function must have type void(void *)");
  }

  auto &context = module.getContext();
  auto *wrapper_type = llvm::FunctionType::get(llvm::Type::getVoidTy(context),
                                               /*isVarArg=*/false);
  auto *wrapper = llvm::Function::Create(
      wrapper_type, linkage, name, module);
  llvm::IRBuilder<> builder(
      llvm::BasicBlock::Create(context, "entry", wrapper));
  auto *pointer_type = llvm::cast<llvm::PointerType>(type->getParamType(0));
  builder.CreateCall(&callback, {llvm::ConstantPointerNull::get(pointer_type)});
  builder.CreateRetVoid();
  return wrapper;
}

} // namespace

class ModuleImpl {
public:
  ModuleImpl()
      : module(
            std::make_unique<llvm::Module>("strobe.jit.generated", context)) {}

  llvm::Value *resolve(Pointer pointer, llvm::IRBuilder<> &builder) {
    if (pointer.m_owner != this || pointer.m_id >= pointers.size()) {
      fail("strobe-jit pointer belongs to a different module");
    }

    llvm::Value *base = pointers[pointer.m_id];
    if (pointer.m_offset == 0) {
      return base;
    }

    return builder.CreateConstGEP1_64(llvm::Type::getInt8Ty(context), base,
                                      pointer.m_offset, "strobe.jit.offset");
  }

  Pointer registerPointer(llvm::Value *value) {
    if (pointers.size() > std::numeric_limits<std::uint32_t>::max()) {
      fail("strobe-jit exhausted its pointer handle space");
    }

    const auto id = static_cast<std::uint32_t>(pointers.size());
    pointers.push_back(value);
    return Pointer{this, id};
  }

  Function registerFunction(llvm::Function *function) {
    if (functions.size() > std::numeric_limits<std::uint32_t>::max()) {
      fail("strobe-jit exhausted its function handle space");
    }

    const auto id = static_cast<std::uint32_t>(functions.size());
    functions.push_back(function);
    return Function{this, id};
  }

  llvm::Function *resolve(Function function) {
    if (function.m_owner != this || function.m_id >= functions.size()) {
      fail("strobe-jit function belongs to a different module");
    }
    return functions[function.m_id];
  }

  llvm::Function *resolve(FnCapture capture) {
    const FnDescriptor *descriptor = capture.m_descriptor;
    if (descriptor == nullptr || descriptor->module == nullptr) {
      fail("strobe-jit captured function has no embedded module; "
           "compile the target with strobe_link_jit");
    }

    auto existing = imports.find(descriptor->module);
    if (existing == imports.end()) {
      existing = import(*descriptor->module).first;
    }

    const ImportedModule &imported = existing->second;
    if (descriptor->function_index >= imported.entry_names.size() ||
        imported.entry_names[descriptor->function_index].empty()) {
      fail("strobe-jit descriptor references a missing module entry");
    }

    llvm::Function *function =
        module->getFunction(imported.entry_names[descriptor->function_index]);
    if (function == nullptr) {
      fail("strobe-jit could not resolve an imported module entry");
    }
    return function;
  }

  llvm::BasicBlock *body(std::uint32_t function_id) {
    if (function_id >= functions.size()) {
      fail("strobe-jit body builder references an invalid function");
    }
    return &functions[function_id]->getEntryBlock();
  }

  llvm::LLVMContext context;
  std::unique_ptr<llvm::Module> module;
  std::vector<llvm::Value *> pointers;
  std::vector<llvm::Function *> functions;
  std::uint64_t next_import_id{};
  std::uint64_t next_storage_id{};
  std::uint64_t next_constant_id{};
  bool has_on_load{};
  bool has_on_unload{};

private:
  struct ImportedModule {
    std::vector<std::string> entry_names;
  };

  std::pair<
      std::unordered_map<const EmbeddedModule *, ImportedModule>::iterator,
      bool>
  import(const EmbeddedModule &embedded) {
    llvm::StringRef bytes(reinterpret_cast<const char *>(embedded.data),
                          embedded.size);
    llvm::MemoryBufferRef buffer(bytes, "strobe.jit.embedded");
    llvm::Expected<std::unique_ptr<llvm::Module>> parsed =
        llvm::parseBitcodeFile(buffer, context);
    if (!parsed) {
      llvm::logAllUnhandledErrors(parsed.takeError(), llvm::errs(),
                                  "strobe-jit bitcode parse failed: ");
      fail("strobe-jit could not parse embedded bitcode");
    }

    std::unique_ptr<llvm::Module> imported_module = std::move(*parsed);

    if (module->getTargetTriple().empty()) {
      module->setTargetTriple(imported_module->getTargetTriple());
    } else if (module->getTargetTriple() !=
               imported_module->getTargetTriple()) {
      fail("strobe-jit cannot combine modules with different targets");
    }

    if (module->getDataLayoutStr().empty()) {
      module->setDataLayout(imported_module->getDataLayout());
    } else if (module->getDataLayout() != imported_module->getDataLayout()) {
      fail("strobe-jit cannot combine modules with different data layouts");
    }

    ImportedModule imported;
    const std::string prefix =
        "__strobe_jit_import_" + std::to_string(next_import_id++) + "_entry_";

    for (llvm::Function &function : *imported_module) {
      llvm::StringRef name = function.getName();
      if (!name.consume_front("__strobe_jit_entry_")) {
        continue;
      }

      std::uint64_t index = 0;
      if (name.getAsInteger(10, index)) {
        fail("strobe-jit embedded entry has an invalid index");
      }

      if (index >= imported.entry_names.size()) {
        imported.entry_names.resize(index + 1);
      }

      imported.entry_names[index] = prefix + std::to_string(index);
      function.setName(imported.entry_names[index]);
    }

    if (llvm::Linker::linkModules(*module, std::move(imported_module))) {
      fail("strobe-jit failed to link embedded bitcode");
    }

    for (const std::string &entry_name : imported.entry_names) {
      if (entry_name.empty()) {
        continue;
      }

      llvm::Function *entry = module->getFunction(entry_name);
      if (entry == nullptr) {
        fail("strobe-jit could not resolve a linked module entry");
      }
      entry->setLinkage(llvm::GlobalValue::InternalLinkage);
      entry->setDSOLocal(true);
      entry->removeFnAttr(llvm::Attribute::NoInline);
      entry->removeFnAttr(llvm::Attribute::OptimizeNone);
      entry->addFnAttr(llvm::Attribute::AlwaysInline);
    }

    const EmbeddedModule *key = &embedded;
    return imports.emplace(key, std::move(imported));
  }

  std::unordered_map<const EmbeddedModule *, ImportedModule> imports;
};

} // namespace strobe::jit::detail

namespace strobe::jit {

Pointer operator+(Pointer lhs, std::size_t offset) noexcept {
  if (offset > std::numeric_limits<std::size_t>::max() - lhs.m_offset) {
    detail::fail("strobe-jit pointer offset overflow");
  }
  lhs.m_offset += offset;
  return lhs;
}

Pointer BodyBuilder::argument() const noexcept {
  llvm::Function *function = m_owner->resolve(Function{m_owner, m_function_id});
  return m_owner->registerPointer(function->getArg(0));
}

Pointer BodyBuilder::alloca(std::size_t size, std::size_t alignment) noexcept {
  detail::validateAlignment(alignment);
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::ArrayType *allocation_type =
      llvm::ArrayType::get(llvm::Type::getInt8Ty(m_owner->context), size);
  llvm::AllocaInst *allocation =
      builder.CreateAlloca(allocation_type, nullptr, "strobe.jit.alloca");
  allocation->setAlignment(llvm::Align(alignment));
  return m_owner->registerPointer(allocation);
}

void BodyBuilder::copy(Pointer destination, Pointer source, std::size_t size,
                       std::size_t destination_alignment,
                       std::size_t source_alignment) noexcept {
  detail::validateAlignment(destination_alignment);
  detail::validateAlignment(source_alignment);

  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *destination_value = m_owner->resolve(destination, builder);
  llvm::Value *source_value = m_owner->resolve(source, builder);
  builder.CreateMemCpy(destination_value, llvm::Align(destination_alignment),
                       source_value, llvm::Align(source_alignment), size);
}

void BodyBuilder::store(Pointer destination, Pointer value) noexcept {
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *destination_value = m_owner->resolve(destination, builder);
  llvm::Value *stored_value = m_owner->resolve(value, builder);
  builder.CreateStore(stored_value, destination_value);
}

void BodyBuilder::store(Pointer destination, Function function) noexcept {
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *destination_value = m_owner->resolve(destination, builder);
  llvm::Function *stored_function = m_owner->resolve(function);
  builder.CreateStore(stored_function, destination_value);
}

void BodyBuilder::storeBytes(Pointer destination, const void *data,
                             std::size_t size, std::size_t alignment) noexcept {
  detail::validateAlignment(alignment);
  const auto *bytes = static_cast<const std::byte *>(data);
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *destination_value = m_owner->resolve(destination, builder);

  for (std::size_t index = 0; index < size; ++index) {
    llvm::Value *byte_address = builder.CreateConstGEP1_64(
        llvm::Type::getInt8Ty(m_owner->context), destination_value, index);
    builder.CreateStore(
        llvm::ConstantInt::get(llvm::Type::getInt8Ty(m_owner->context),
                               std::to_integer<unsigned char>(bytes[index])),
        byte_address);
  }
}

void BodyBuilder::call(FnCapture function, Pointer argument) noexcept {
  llvm::Function *callee = m_owner->resolve(function);
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *argument_value = m_owner->resolve(argument, builder);
  builder.CreateCall(callee, {argument_value});
}

void BodyBuilder::call(Function function, Pointer argument) noexcept {
  llvm::Function *callee = m_owner->resolve(function);
  llvm::IRBuilder<> builder(m_owner->body(m_function_id));
  llvm::Value *argument_value = m_owner->resolve(argument, builder);
  builder.CreateCall(callee, {argument_value});
}

void BodyBuilder::switch_call(Pointer selector, std::span<const Function> cases,
                              Pointer argument) noexcept {
  auto *function = m_owner->resolve(Function{m_owner, m_function_id});
  llvm::IRBuilder<> builder(&function->getEntryBlock());
  auto *index = builder.CreateAlignedLoad(builder.getInt32Ty(),
                                          m_owner->resolve(selector, builder),
                                          llvm::Align(alignof(std::uint32_t)));
  auto *argument_value = m_owner->resolve(argument, builder);
  auto *exit =
      llvm::BasicBlock::Create(m_owner->context, "switch.exit", function);
  auto *dispatch =
      builder.CreateSwitch(index, exit, static_cast<unsigned>(cases.size()));
  for (std::size_t i = 0; i < cases.size(); ++i) {
    auto *block = llvm::BasicBlock::Create(m_owner->context, "switch.case",
                                           function, exit);
    dispatch->addCase(builder.getInt32(static_cast<std::uint32_t>(i)), block);
    builder.SetInsertPoint(block);
    builder.CreateCall(m_owner->resolve(cases[i]), {argument_value});
    builder.CreateBr(exit);
  }
  builder.SetInsertPoint(exit);
  builder.CreateRetVoid();
}

Module::Module() noexcept : m_internal(new detail::ModuleImpl) {}

Module::Module(Module &&other) noexcept
    : m_internal(std::exchange(other.m_internal, nullptr)) {}

Module &Module::operator=(Module &&other) noexcept {
  if (this == &other) {
    return *this;
  }

  delete m_internal;
  m_internal = std::exchange(other.m_internal, nullptr);
  return *this;
}

Module::~Module() noexcept { delete m_internal; }

BodyBuilder Module::beginDefinition(std::string_view name,
                                    Linkage linkage) noexcept {
  if (m_internal == nullptr) {
    detail::fail("strobe-jit cannot use a moved-from module");
  }

  llvm::StringRef function_name(name.data(), name.size());
  if (function_name.empty()) {
    detail::fail("strobe-jit function name cannot be empty");
  }
  if (function_name == detail::shutdown_symbol) {
    detail::fail("strobe-jit function name is reserved for shutdown");
  }
  if (m_internal->module->getFunction(function_name) != nullptr) {
    detail::fail("strobe-jit function name is already defined");
  }

  llvm::FunctionType *function_type = llvm::FunctionType::get(
      llvm::Type::getVoidTy(m_internal->context),
      {llvm::PointerType::getUnqual(m_internal->context)}, false);
  llvm::GlobalValue::LinkageTypes llvm_linkage;
  switch (linkage) {
  case Linkage::External:
    llvm_linkage = llvm::GlobalValue::ExternalLinkage;
    break;
  case Linkage::Internal:
    llvm_linkage = llvm::GlobalValue::InternalLinkage;
    break;
  default:
    detail::fail("strobe-jit received an invalid function linkage");
  }

  llvm::Function *function = llvm::Function::Create(
      function_type, llvm_linkage, function_name, *m_internal->module);
  llvm::BasicBlock::Create(m_internal->context, "entry", function);

  Function handle = m_internal->registerFunction(function);
  return BodyBuilder{m_internal, handle.m_id};
}

Function Module::finishDefinition(BodyBuilder &builder) noexcept {
  if (builder.m_owner != m_internal) {
    detail::fail("strobe-jit body builder belongs to a different module");
  }

  llvm::Function *function =
      m_internal->resolve(Function{m_internal, builder.m_function_id});
  llvm::BasicBlock &block = function->getEntryBlock();
  if (block.empty() || !block.back().isTerminator()) {
    llvm::IRBuilder<> ir_builder(&block);
    ir_builder.CreateRetVoid();
  }

  if (llvm::verifyFunction(*function, &llvm::errs())) {
    detail::fail("strobe-jit generated an invalid function");
  }

  return Function{m_internal, builder.m_function_id};
}

Pointer Module::constant(const void *data, std::size_t size,
                         std::size_t alignment) noexcept {
  if (m_internal == nullptr) {
    detail::fail("strobe-jit cannot use a moved-from module");
  }
  if (data == nullptr && size != 0) {
    detail::fail("strobe-jit constant data cannot be null");
  }
  detail::validateAlignment(alignment);

  llvm::ArrayRef<std::uint8_t> bytes(static_cast<const std::uint8_t *>(data),
                                     size);
  llvm::Constant *initializer =
      llvm::ConstantDataArray::get(m_internal->context, bytes);
  auto *global = new llvm::GlobalVariable(
      *m_internal->module, initializer->getType(), true,
      llvm::GlobalValue::PrivateLinkage, initializer,
      "__strobe_jit_constant_" +
          std::to_string(m_internal->next_constant_id++));
  global->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
  global->setAlignment(llvm::Align(alignment));
  return m_internal->registerPointer(global);
}

Pointer Module::storage(std::size_t size, std::size_t alignment) noexcept {
  if (m_internal == nullptr) {
    detail::fail("strobe-jit cannot use a moved-from module");
  }
  detail::validateAlignment(alignment);

  llvm::ArrayType *storage_type =
      llvm::ArrayType::get(llvm::Type::getInt8Ty(m_internal->context), size);
  auto *global = new llvm::GlobalVariable(
      *m_internal->module, storage_type, false,
      llvm::GlobalValue::InternalLinkage,
      llvm::ConstantAggregateZero::get(storage_type),
      "__strobe_jit_storage_" + std::to_string(m_internal->next_storage_id++));
  global->setAlignment(llvm::Align(alignment));
  return m_internal->registerPointer(global);
}

void Module::on_load(Function function) noexcept {
  if (m_internal == nullptr) {
    detail::fail("strobe-jit cannot use a moved-from module");
  }
  if (m_internal->has_on_load) {
    detail::fail("strobe-jit module already has an on-load function");
  }

  auto *wrapper = detail::createLifecycleWrapper(
      *m_internal->module, *m_internal->resolve(function),
      "__strobe_jit_on_load", llvm::GlobalValue::InternalLinkage);
  llvm::appendToGlobalCtors(*m_internal->module, wrapper, 65535);
  m_internal->has_on_load = true;
}

void Module::on_unload(Function function) noexcept {
  if (m_internal == nullptr) {
    detail::fail("strobe-jit cannot use a moved-from module");
  }
  if (m_internal->has_on_unload) {
    detail::fail("strobe-jit module already has an on-unload function");
  }

  detail::createLifecycleWrapper(
      *m_internal->module, *m_internal->resolve(function),
      detail::shutdown_symbol, llvm::GlobalValue::ExternalLinkage);
  m_internal->has_on_unload = true;
}

Dylib Module::compile() const {
  ZoneScopedN("jit::Module::compile");
  if (m_internal == nullptr) {
    throw std::logic_error("strobe-jit cannot compile a moved-from module");
  }

  std::unique_ptr<llvm::Module> compiled_module =
      llvm::CloneModule(*m_internal->module);

  std::string verification_error;
  llvm::raw_string_ostream verification_stream(verification_error);
  if (llvm::verifyModule(*compiled_module, &verification_stream)) {
    verification_stream.flush();
    detail::compileFail("strobe-jit generated an invalid module: " +
                        verification_error);
  }

  std::unique_ptr<llvm::TargetMachine> target_machine =
      detail::createTargetMachine(*compiled_module);
  detail::optimizeModule(*compiled_module, *target_machine);

  llvm::SmallString<128> object_path;
  int object_descriptor = -1;
  if (const std::error_code error = llvm::sys::fs::createTemporaryFile(
          "strobe-jit", "o", object_descriptor, object_path)) {
    detail::compileFail(
        "strobe-jit failed to create a temporary object file: " +
        error.message());
  }
  llvm::FileRemover remove_object(object_path);
  detail::emitObject(*compiled_module, *target_machine, object_descriptor);

  llvm::SmallString<128> dylib_path;
  if (const std::error_code error =
          llvm::sys::fs::createTemporaryFile("strobe-jit", "so", dylib_path)) {
    detail::compileFail(
        "strobe-jit failed to create a temporary dynamic library: " +
        error.message());
  }
  llvm::FileRemover remove_dylib(dylib_path);

  detail::linkSharedObject(object_path, dylib_path);
  return Dylib::load(std::filesystem::path(dylib_path.c_str()));
}

} // namespace strobe::jit
