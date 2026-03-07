#include "mir/MIR.h"

namespace mir {

MIRContext& DefaultContext() {
  static MIRContext ctx;
  return ctx;
}

}  // namespace mir
