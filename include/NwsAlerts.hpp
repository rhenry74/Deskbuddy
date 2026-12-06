#pragma once

#include <WString.h>

enum class NwsAlertState { Waiting, Current, Unavailable, OutsideCoverage, Stale };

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

void updateNwsAlerts(float latitude, float longitude, bool canUseTls);
void resetNwsAlerts();
NwsAlertState nwsAlertState();
const NwsAlerts &nwsAlerts();
