#include "mediaserverconfig.h"

#include <strings.h>
#include "configfile.h"
#include "addressprofiles.h"
#include "ipaddress.h"
#include "speech/speechservice.h"

namespace
{

void ReadInternalIp(ConfigSection& network, MediaserverConfig& config)
{
	network.StringList("internal_ip", config.internalIp, 2);
	int families[2] = { AF_UNSPEC, AF_UNSPEC };
	for (size_t i = 0; i < config.internalIp.size(); ++i)
	{
		const IPAddress address = IPAddress::Parse(config.internalIp[i]);
		if (!address.IsSet())
			network.Fail("internal_ip", "'network.internal_ip' holds \"" + config.internalIp[i] + "\", which is not an IP address literal");
		families[i] = address.Family();
	}
	if (families[0] != AF_UNSPEC && families[0] == families[1])
		network.Fail("internal_ip", "'network.internal_ip' holds two addresses of the same family");
}

void ReadInterface(ConfigSection& network, const char* ifKey, const char* familyKey,
                   std::string& name, std::string& family)
{
	network.String(ifKey, name);
	network.String(familyKey, family, false);
	if (family != "v4" && family != "v6" && family != "both")
		network.Fail(familyKey, std::string("'network.") + familyKey + "' must be \"v4\", \"v6\" or \"both\"");
	// "v4" is the default: writing it alone changes nothing.
	if (family != "v4" && name.empty())
		network.Fail(familyKey, std::string("'network.") + familyKey + "' needs 'network." + ifKey + "'");
}

void ReadNetwork(ConfigSection network, MediaserverConfig& config)
{
	// Literals or host names, resolved at startup: AddressProfiles checks the families.
	network.StringList("public_ip", config.publicIp, 2);
	ReadInternalIp(network, config);
	ReadInterface(network, "public_if", "public_family", config.publicIf, config.publicFamily);
	ReadInterface(network, "internal_if", "internal_family", config.internalIf, config.internalFamily);

	network.String("nat", config.nat);
	if (!config.nat.empty() && strcasecmp(config.nat.c_str(), "auto") != 0 && !IPAddress::Parse(config.nat).IsSet())
		network.Fail("nat", "'network.nat' must be \"auto\" or an IPv4 address literal");

	network.String("stun_server", config.stunServer, false);
	network.Int("stun_check_secs", config.stunCheckSecs, 0, 86400);

	network.String("default_profile", config.defaultProfile, false);
	AddressProfiles::Id id;
	if (network.Has("default_profile") && !AddressProfiles::ParseId(config.defaultProfile.c_str(), id))
		network.Fail("default_profile", "'network.default_profile' must be publicv4, publicv6, internalv4 or internalv6");

	network.RejectUnknown();
}

void Read(ConfigSection root, MediaserverConfig& config)
{
	ConfigSection log = root.Section("log");
	log.Bool("debug", config.logDebug);
	log.RejectUnknown();

	ConfigSection control = root.Section("control");
	control.Int("port", config.controlPort, 1, 65535);
	control.Int("max_connections", config.controlMaxConnections, 2, 4096);
	control.RejectUnknown();

	ConfigSection rtmp = root.Section("rtmp");
	rtmp.Int("port", config.rtmpPort, 1, 65535);
	rtmp.RejectUnknown();

	ConfigSection tls = root.Section("tls");
	tls.String("cert", config.tlsCert, false);
	tls.String("key", config.tlsKey, false);
	tls.RejectUnknown();

	ConfigSection websocket = root.Section("websocket");
	websocket.Int("port", config.websocketPort, 1, 65535);
	websocket.String("host", config.websocketHost);
	websocket.Bool("secure", config.websocketSecure);
	config.websocketCert = config.tlsCert;
	config.websocketKey = config.tlsKey;
	websocket.String("cert", config.websocketCert, false);
	websocket.String("key", config.websocketKey, false);
	ConfigSection client = websocket.Section("client");
	client.Bool("verify", config.websocketClientVerify);
	client.String("ca", config.websocketClientCa);
	client.RejectUnknown();
	websocket.RejectUnknown();

	// RTPSession::SetPortRange would correct these values without a word.
	ConfigSection rtp = root.Section("rtp");
	rtp.Int("min_port", config.rtpMinPort, 1024, 65535);
	rtp.Int("max_port", config.rtpMaxPort, 1024, 65535);
	if (config.rtpMaxPort - config.rtpMinPort < 50)
		rtp.Fail(rtp.Has("max_port") ? "max_port" : "min_port", "'rtp.max_port' must exceed 'rtp.min_port' by 50 at least");
	rtp.RejectUnknown();

	ReadNetwork(root.Section("network"), config);

	ConfigSection media = root.Section("media");
	media.Int("vad_period_ms", config.vadPeriodMs, 0, 3600000);
	media.Bool("hwaccel", config.hwaccel);
	media.Int("hwprobe_timeout_secs", config.hwprobeTimeoutSecs, 1, 600);
	media.RejectUnknown();

	ConfigSection events = root.Section("events");
	events.Int("queue_expires_secs", config.eventQueueExpiresSecs, 0, 86400);
	events.RejectUnknown();

	ConfigSection speech = root.Section("speech");
	speech.String("url", config.speechUrl);
	speech.String("streaming_url", config.speechStreamingUrl);
	speech.String("account", config.speechAccount);
	std::string error;
	if (!SpeechService::CheckConfig(config.speechUrl, config.speechStreamingUrl, config.speechAccount, error))
		speech.Fail("", "[speech]: " + error);
	speech.RejectUnknown();

#ifdef MOTELI
	ConfigSection moteli = root.Section("moteli");
	moteli.String("queue", config.moteliQueue, false);
	moteli.String("host", config.moteliHost);
	moteli.RejectUnknown();
#else
	if (root.Has("moteli"))
		root.Fail("moteli", "section 'moteli' needs a mediaserver built with MOTELI=yes");
#endif

	root.RejectUnknown();
}

}

std::shared_ptr<const MediaserverConfig> MediaserverConfig::Parse(const std::string& text, const std::string& file, std::string& error)
{
	auto config = std::make_shared<MediaserverConfig>();
	try
	{
		Read(ConfigFile(file, text).Root(), *config);
	}
	catch (const ConfigError& e)
	{
		error = e.message;
		return nullptr;
	}
	return config;
}

std::shared_ptr<const MediaserverConfig> MediaserverConfig::Load(const std::string& path, std::string& error)
{
	std::string text;
	if (!ConfigFile::ReadText(path, text, error))
		return nullptr;
	return Parse(text, path, error);
}
