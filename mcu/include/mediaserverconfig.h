#ifndef MEDIASERVERCONFIG_H
#define MEDIASERVERCONFIG_H

#include <memory>
#include <string>
#include <vector>

/**
 * mediaserver.toml (docs/conception/CONFIG-TOML/SPEC.md §3), immutable once
 * parsed. A missing key takes its default; an unknown key, a wrong type or a
 * value out of bounds is an error.
 */
struct MediaserverConfig
{
	static constexpr const char* DefaultPath = "/etc/mediaserver/mediaserver.toml";

	bool		logDebug = false;

	int		controlPort = 8080;
	int		controlMaxConnections = 15;
	int		rtmpPort = 1935;

	std::string	tlsCert = "/etc/mediaserver/mcu.crt";
	std::string	tlsKey = "/etc/mediaserver/mcu.key";

	int		websocketPort = 9090;
	std::string	websocketHost;
	bool		websocketSecure = false;
	// Parse() fills them with tlsCert and tlsKey when the file leaves them out.
	std::string	websocketCert;
	std::string	websocketKey;
	bool		websocketClientVerify = true;
	std::string	websocketClientCa;

	int		rtpMinPort = 49152;
	int		rtpMaxPort = 65535;

	std::vector<std::string> publicIp;
	std::vector<std::string> internalIp;
	// Empty: no detection on that side. Family: "v4", "v6" or "both".
	std::string	publicIf;
	std::string	publicFamily = "v4";
	std::string	internalIf;
	std::string	internalFamily = "v4";
	std::string	nat;
	std::string	stunServer = "stun.l.google.com:19302";
	// 0: the periodic public connectivity check is off.
	int		stunCheckSecs = 0;
	// Empty: the file does not choose, AddressProfiles keeps publicv4.
	std::string	defaultProfile;

	int		vadPeriodMs = 5000;
	bool		hwaccel = true;
	int		hwprobeTimeoutSecs = 10;

	int		eventQueueExpiresSecs = 60;

	std::string	speechUrl;
	std::string	speechStreamingUrl;
	std::string	speechAccount;

	std::string	moteliQueue = "mcu1";
	std::string	moteliHost;

	// `file` only names the source in the messages.
	static std::shared_ptr<const MediaserverConfig> Parse(const std::string& text, const std::string& file, std::string& error);
	static std::shared_ptr<const MediaserverConfig> Load(const std::string& path, std::string& error);
};

#endif
