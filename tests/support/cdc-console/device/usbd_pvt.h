#pragma once

namespace HostCdc {
inline bool tx_in_flight = false;
}

inline bool usbd_edpt_claim(int, int) { return !HostCdc::tx_in_flight; }
inline bool usbd_edpt_release(int, int) { return true; }
