#include "engine_common.h"
namespace eng_co {
#include "engines/cjorg/CjOrgan.cpp"
}
mpc::Plugin* make_engine_co() { return new eng_co::CjOrgan(); }
