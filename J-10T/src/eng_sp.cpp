#include "engine_common.h"
namespace eng_sp {
#include "engines/sprocket/Sprocket.cpp"
}
mpc::Plugin* make_engine_sp() { return new eng_sp::Sprocket(); }
