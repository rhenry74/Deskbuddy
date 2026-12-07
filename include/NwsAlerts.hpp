#pragma once

#include <WString.h>

enum class NwsAlertState { Waiting, Offline, Current, LowMemory, Unavailable, OutsideCoverage, Stale };

struct NwsAlert {
  String event;
  String headline;
  String severity;
};

constexpr size_t nwsDisplayedAlerts = 3;
struct NwsAlerts {
  NwsAlert alerts[nwsDisplayedAlerts];
  size_t count = 0;
  size_t shown = 0;
  unsigned revision = 0;
};

// Returns the headline of the highest-severity new Severe or Extreme alert.
String updateNwsAlerts(float latitude, float longitude, bool canUseTls);
void resetNwsAlerts();
NwsAlertState nwsAlertState();
const NwsAlerts &nwsAlerts();
