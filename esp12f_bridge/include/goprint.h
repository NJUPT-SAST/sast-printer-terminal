#pragma once

#include "protocol.h"

namespace bridge {

// The reader returns a byte, -1 for EOF or -2 for a transport failure.
using ReadByte = int (*)(void *context);
QueryResult readGoPrintResponse(ReadByte read, void *context, const char *printerId);

} // namespace bridge
