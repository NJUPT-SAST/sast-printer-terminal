#pragma once

#include "protocol.h"

void startStm32Feed();
bool handleStm32Feed(const bridge::Frame &request, bridge::Frame &reply);
