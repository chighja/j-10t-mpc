#include "engine_common.h"
namespace eng_hx {
#include "engines/hexa/Hexa.cpp"
}
mpc::Plugin* make_engine_hx() { return new eng_hx::Hexa(); }
