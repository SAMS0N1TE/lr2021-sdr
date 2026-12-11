// SPDX-License-Identifier: MIT
// Headers that compiled as C++ on a3829323 must stay C++-clean; the SoapySDR
// module includes lr2021_iq_dev.h. lr2021_iq_queue.h is left out: it did not
// compile as C++ there.
#include "lriq.h"
#include "lr2021_iq.h"
#include "lr2021_iq_dev.h"
#include "lr2021_iq_tx.h"
#include "lr2021_bridge.h"
#include "lr2021_host.h"
int main() { return 0; }
