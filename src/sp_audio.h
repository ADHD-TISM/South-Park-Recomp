#pragma once
#include "librecomp/rsp.hpp"

namespace sp {
    // The game's sound mixer (sp_audio.cpp): the function that runs this audio task.
    RspUcodeFunc* audio_task(const OSTask* task);
}
