#pragma once

namespace bridge_config {

constexpr char wifiSsid[] = "";
constexpr char wifiPassword[] = "";
constexpr char goPrintHost[] = ""; // Hostname only, matching the certificate.
constexpr unsigned goPrintPort = 443;
constexpr char deviceKey[] = "";
constexpr char ntpServer[] = "pool.ntp.org";
constexpr char rootCaPem[] = R"PEM(
-----BEGIN CERTIFICATE-----
Insert the trust anchor PEM here.
-----END CERTIFICATE-----
)PEM";

} // namespace bridge_config
