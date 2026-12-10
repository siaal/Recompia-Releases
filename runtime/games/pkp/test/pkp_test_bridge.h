// SPDX-License-Identifier: GPL-3.0-or-later
// Test tool: a loopback RPC server for a driver that runs several game processes (tools/coop-test/run2.py). Off unless NXRT_TEST_BRIDGE_PORT
// is set. See pkp_test_bridge.cpp. Only built with NXRT_TESTTOOLS (the table in pkp_game.cpp). A feature of the registry.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kTestBridgeFeature;

}  // namespace nxrt::games::pkp
