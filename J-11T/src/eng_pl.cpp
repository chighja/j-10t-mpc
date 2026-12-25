#include "engine_common.h"
namespace eng_pl {
#include "engines/pluto/dsp_math.h"
#include "engines/pluto/fx_params.cpp"
#include "engines/pluto/params.cpp"
#include "engines/pluto/fx.cpp"
#include "engines/pluto/engine.cpp"
#include "engines/pluto/Pluto.cpp"
}
mpc::Plugin* make_engine_pl() { return new eng_pl::Pluto(); }
