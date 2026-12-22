#ifndef PYCP_RUNTIME_HPP
#define PYCP_RUNTIME_HPP

// Public C++ entry point for embeddings and AOT-generated projects.
// Internal runtime headers remain available for low-level extensions, but new
// code should prefer this umbrella and the stable ABI / interop layers.

#include "abi/PycpABI.hpp"
#include "abi/PycpCApiCpp.hpp"
#include "abi/PycpInterop.hpp"
#include "abi/PycpScope.hpp"
#include "object/PycpConfig.hpp"

#endif // PYCP_RUNTIME_HPP
