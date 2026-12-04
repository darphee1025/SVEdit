#include "app/Version.h"

#ifndef SVEDIT_VERSION_STRING
#define SVEDIT_VERSION_STRING "dev"
#endif

namespace svedit {

QString versionString() {
	return QStringLiteral(SVEDIT_VERSION_STRING);
}

} // namespace svedit
