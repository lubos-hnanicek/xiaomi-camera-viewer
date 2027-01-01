#include "ui/Locale.h"
#include <cassert>
#include <string_view>
int main() {
    using namespace xv::i18n;
    assert(std::string_view(tr("File")) == "File");
    spanish = true;
    assert(std::string_view(tr("Language")) == "Idioma");
    assert(std::string_view(tr("Camera settings")) == "Ajustes de cámara");
    assert(std::string_view(tr("untranslated")) == "untranslated");
    assert(tr(nullptr) == nullptr);
}
