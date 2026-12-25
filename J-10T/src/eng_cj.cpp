#include "engine_common.h"
namespace eng_cj {
#include "engines/cj90/Cj90.cpp"
}
mpc::Plugin* make_engine_cj() { return new eng_cj::Cj90(); }
