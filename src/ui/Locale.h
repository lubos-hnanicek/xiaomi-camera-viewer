#pragma once
#include "ui/Spanish.h"
namespace xv::i18n {
inline bool spanish = false;
inline const char* tr(const char* english) { return spanish && english ? translateSpanish(english) : english; }
}
