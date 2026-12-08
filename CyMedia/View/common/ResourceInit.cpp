#include "common/ResourceInit.h"

#include <QtCore/QtGlobal>

namespace CyMedia {
    void ensureResources() {
        static const bool initialized = []() {
            Q_INIT_RESOURCE(CyMedia);
            return true;
        }();
        (void)initialized;
    }
}
