#include "DeskBuddyFeatures.hpp"

#if DESKBUDDY_NWS_ALERTS
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "NwsAlerts.hpp"

namespace {
constexpr unsigned long pollIntervalMs = 120000;
constexpr unsigned long staleAfterMs = 2 * pollIntervalMs;
// https://letsencrypt.org/certs/isrgrootx1.pem
constexpr char rootCa[] = R"PEM(-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----
)PEM";

NwsAlerts alerts;
NwsAlertState state = NwsAlertState::Waiting;
unsigned long lastAttempt = 0;
unsigned long lastSuccess = 0;
bool attempted = false;

int severityRank(const char *severity) {
  if (strcmp(severity, "Extreme") == 0) return 4;
  if (strcmp(severity, "Severe") == 0) return 3;
  if (strcmp(severity, "Moderate") == 0) return 2;
  if (strcmp(severity, "Minor") == 0) return 1;
  return 0;
}

void setState(NwsAlertState next) {
  if (state != next) {
    state = next;
    ++alerts.revision;
  }
}

bool loadAlerts(HTTPClient &http) {
  JsonDocument filter;
  JsonObject fields = filter["features"][0]["properties"].to<JsonObject>();
  fields["event"] = true;
  fields["headline"] = true;
  fields["severity"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter))) return false;
  const JsonArrayConst entries = doc["features"];
  if (entries.isNull()) return false;

  alerts.count = 0;
  alerts.shown = 0;
  for (JsonObjectConst entry : entries) {
    const JsonObjectConst properties = entry["properties"];
    const char *event = properties["event"] | "";
    if (!*event) return false;

    ++alerts.count;
    const char *severity = properties["severity"] | "";
    const int rank = severityRank(severity);
    size_t at = 0;
    while (at < alerts.shown && severityRank(alerts.alerts[at].severity.c_str()) >= rank) ++at;
    if (at == nwsDisplayedAlerts) continue;
    if (alerts.shown < nwsDisplayedAlerts) ++alerts.shown;
    for (size_t i = alerts.shown - 1; i > at; --i) {
      alerts.alerts[i] = std::move(alerts.alerts[i - 1]);
    }
    alerts.alerts[at].event = event;
    alerts.alerts[at].severity = severity;
    alerts.alerts[at].headline = properties["headline"] | "";
  }
  for (size_t i = alerts.shown; i < nwsDisplayedAlerts; ++i) alerts.alerts[i] = NwsAlert{};
  ++alerts.revision;
  return true;
}
}  // namespace

void resetNwsAlerts() {
  for (NwsAlert &alert : alerts.alerts) alert = NwsAlert{};
  alerts.count = alerts.shown = 0;
  ++alerts.revision;
  state = NwsAlertState::Waiting;
  attempted = false;
}

void updateNwsAlerts(float latitude, float longitude, bool canUseTls) {
  if (state == NwsAlertState::OutsideCoverage || WiFi.status() != WL_CONNECTED) return;
  const unsigned long now = millis();
  if (attempted && now - lastAttempt < pollIntervalMs) return;
  if (!canUseTls) {
    if (state == NwsAlertState::Waiting) setState(NwsAlertState::Unavailable);
    return;
  }
  attempted = true;
  lastAttempt = now;

  WiFiClientSecure client;
  client.setCACert(rootCa);
  client.setHandshakeTimeout(5);
  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(3500);
  http.useHTTP10(true);
  http.setUserAgent("DeskBuddy CYD (https://github.com/RolfKoenders/Deskbuddy)");
  const String url = "https://api.weather.gov/alerts/active?status=actual&point=" +
                     String(latitude, 4) + "," + String(longitude, 4);
  if (!http.begin(client, url)) {
    setState(NwsAlertState::Unavailable);
    return;
  }
  http.addHeader("Accept", "application/geo+json");
  const int code = http.GET();
  if (code == 200 && loadAlerts(http)) {
    lastSuccess = millis();
    setState(NwsAlertState::Current);
    Serial.printf("Weather: NWS returned %u active alerts\n", static_cast<unsigned>(alerts.count));
  } else if (code == 400 && http.getString().indexOf("out of bounds") >= 0) {
    setState(NwsAlertState::OutsideCoverage);
    Serial.println("Weather: location outside NWS alert coverage");
  } else {
    setState(NwsAlertState::Unavailable);
    Serial.printf("Weather: NWS alerts unavailable (HTTP %d)\n", code);
  }
  http.end();
}

NwsAlertState nwsAlertState() {
  if (state == NwsAlertState::Current && millis() - lastSuccess >= staleAfterMs) return NwsAlertState::Stale;
  return state;
}

const NwsAlerts &nwsAlerts() {
  return alerts;
}
#endif
