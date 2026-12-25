#include "engine_common.h"
namespace eng_pr {
#include "engines/prism/Prism.cpp"
}
mpc::Plugin* make_engine_pr() { return new eng_pr::Prism(); }
