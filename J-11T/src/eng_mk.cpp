#include "engine_common.h"
namespace eng_mk {
#include "engines/microklone/MicroKLONE.cpp"
}
mpc::Plugin* make_engine_mk() { return new eng_mk::MicroKLONE(); }
