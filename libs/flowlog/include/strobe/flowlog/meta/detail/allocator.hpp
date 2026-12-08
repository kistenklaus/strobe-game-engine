#pragma once

#include "strobe/core/logic/engine.hpp"
#include "strobe/core/memory/allocator_ref.hpp"
#include "strobe/core/memory/mallocator.hpp"
namespace strobe::flowlog::meta::detail {

using allocator = Mallocator;
using allocator_ref = AllocatorReference<allocator>;

using engine_t = logic::Engine<allocator_ref>;


}
