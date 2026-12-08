#pragma once

// ——— Core types and utilities ———


// ——— Object protocol (includes none.h internally) ———
#include "pyish/object.h"     // declares object<Derived>
//#include "pyish/object.tpp"   // defines object<Derived> implementation
#include "pyish/exceptions.h"
#include "pyish/iterator.h"

// ——— String class (depends on object.tpp) ———
#include "pyish/str.h"
#include "pyish/none.h"

#include "pyish/builtins.h"   // defines object<Derived> implementation
#include "pyish/runtime.h"
#include "pyish/io.h"        // open, print, input, sys.stdout
#include "pyish/collections/abc/immutable_sequence.h"
#include "pyish/collections/abc/mutable_sequence.h"

// ——— Standard library includes (for completeness) ———
#include <string>
#include <vector>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <cstddef>

// ——— Export key types ———
namespace pyish {
    // code_point is defined in str.h, but we re-export for convenience
    using code_point = uint32_t;
}

// ——— Convenience includes ———
// (Optional: add if you need ICU types directly)
