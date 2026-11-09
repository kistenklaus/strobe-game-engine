#pragma once


#include <cstdint>
#include <string_view>
namespace strobe::flow {

struct resource {
  uint32_t resource;
};

resource decl_resource(std::string_view name) {
  return {};
}

}
