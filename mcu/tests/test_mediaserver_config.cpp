/**
 * test_mediaserver_config.cpp — mediaserver.toml (docs/conception/CONFIG-TOML/SPEC.md
 * §2 and §3): defaults, strictness, positions in the messages, shipped example.
 */
#include <gtest/gtest.h>

#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include "mediaserverconfig.h"

namespace
{

const char* const File = "test.toml";

std::shared_ptr<const MediaserverConfig> Parse(const std::string& text, std::string& error)
{
	return MediaserverConfig::Parse(text, File, error);
}

void ExpectRejected(const std::string& text, const std::string& expectedError)
{
	std::string error;
	EXPECT_FALSE(Parse(text, error)) << text;
	EXPECT_NE(std::string::npos, error.find(expectedError)) << "error was: " << error;
}

std::string ReadExample()
{
	std::ifstream in(MEDIASERVER_TOML_EXAMPLE);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

}

TEST(MediaserverConfig, AnEmptyFileTakesEveryDefault)
{
	std::string error;
	auto config = Parse("", error);
	ASSERT_TRUE(config) << error;

	EXPECT_FALSE(config->logDebug);
	EXPECT_EQ(8080, config->controlPort);
	EXPECT_EQ(15, config->controlMaxConnections);
	EXPECT_EQ(1935, config->rtmpPort);
	EXPECT_EQ("/etc/mediaserver/mcu.crt", config->tlsCert);
	EXPECT_EQ("/etc/mediaserver/mcu.key", config->tlsKey);
	EXPECT_EQ(9090, config->websocketPort);
	EXPECT_EQ("", config->websocketHost);
	EXPECT_FALSE(config->websocketSecure);
	EXPECT_EQ("/etc/mediaserver/mcu.crt", config->websocketCert);
	EXPECT_EQ("/etc/mediaserver/mcu.key", config->websocketKey);
	EXPECT_TRUE(config->websocketClientVerify);
	EXPECT_EQ("", config->websocketClientCa);
	EXPECT_EQ(49152, config->rtpMinPort);
	EXPECT_EQ(65535, config->rtpMaxPort);
	EXPECT_TRUE(config->publicIp.empty());
	EXPECT_TRUE(config->internalIp.empty());
	EXPECT_EQ("", config->publicIf);
	EXPECT_EQ("v4", config->publicFamily);
	EXPECT_EQ("", config->internalIf);
	EXPECT_EQ("v4", config->internalFamily);
	EXPECT_EQ("", config->nat);
	EXPECT_EQ("stun.l.google.com:19302", config->stunServer);
	EXPECT_EQ("", config->defaultProfile) << "empty: AddressProfiles keeps publicv4";
	EXPECT_EQ(5000, config->vadPeriodMs);
	EXPECT_TRUE(config->hwaccel);
	EXPECT_EQ(10, config->hwprobeTimeoutSecs);
	EXPECT_EQ(60, config->eventQueueExpiresSecs);
	EXPECT_EQ("", config->speechUrl);
	EXPECT_EQ("", config->speechStreamingUrl);
	EXPECT_EQ("", config->speechAccount);
}

TEST(MediaserverConfig, TheSpecExampleIsRead)
{
	std::string error;
	auto config = Parse(R"(
[control]
port = 9090
max_connections = 100

[websocket]
port = 8100

[network]
public_ip = ["203.0.113.12"]
)", error);
	ASSERT_TRUE(config) << error;
	EXPECT_EQ(9090, config->controlPort);
	EXPECT_EQ(100, config->controlMaxConnections);
	EXPECT_EQ(8100, config->websocketPort);
	ASSERT_EQ(1u, config->publicIp.size());
	EXPECT_EQ("203.0.113.12", config->publicIp[0]);
}

TEST(MediaserverConfig, EveryKeyIsRead)
{
	std::string error;
	auto config = Parse(R"(
[log]
debug = true
[rtmp]
port = 1936
[tls]
cert = "/a.crt"
key = "/a.key"
[websocket]
host = "ws.example.net"
secure = true
[websocket.client]
verify = false
ca = "/ca.pem"
[rtp]
min_port = 20000
max_port = 20100
[network]
public_ip = ["10.0.0.5", "2001:db8::5"]
internal_ip = ["127.0.0.1"]
public_if = "ens18"
public_family = "both"
internal_if = "ens19"
internal_family = "v6"
nat = "AUTO"
stun_server = "stun.example.net"
default_profile = "internalv4"
[media]
vad_period_ms = 0
hwaccel = false
hwprobe_timeout_secs = 3
[events]
queue_expires_secs = 0
[speech]
url = "http://speech:9200"
streaming_url = "ws://speech:9201"
account = "acme"
)", error);
	ASSERT_TRUE(config) << error;
	EXPECT_TRUE(config->logDebug);
	EXPECT_EQ(1936, config->rtmpPort);
	EXPECT_EQ("ws.example.net", config->websocketHost);
	EXPECT_TRUE(config->websocketSecure);
	EXPECT_EQ("/a.crt", config->websocketCert) << "wss:// inherits [tls]";
	EXPECT_EQ("/a.key", config->websocketKey);
	EXPECT_FALSE(config->websocketClientVerify);
	EXPECT_EQ("/ca.pem", config->websocketClientCa);
	EXPECT_EQ(20000, config->rtpMinPort);
	EXPECT_EQ(20100, config->rtpMaxPort);
	EXPECT_EQ(2u, config->publicIp.size());
	EXPECT_EQ("ens18", config->publicIf);
	EXPECT_EQ("both", config->publicFamily);
	EXPECT_EQ("ens19", config->internalIf);
	EXPECT_EQ("v6", config->internalFamily);
	EXPECT_EQ("AUTO", config->nat);
	EXPECT_EQ("stun.example.net", config->stunServer);
	EXPECT_EQ("internalv4", config->defaultProfile);
	EXPECT_EQ(0, config->vadPeriodMs);
	EXPECT_FALSE(config->hwaccel);
	EXPECT_EQ(3, config->hwprobeTimeoutSecs);
	EXPECT_EQ(0, config->eventQueueExpiresSecs);
	EXPECT_EQ("acme", config->speechAccount);
}

TEST(MediaserverConfig, ACertificateDoesNotTurnWssOn)
{
	std::string error;
	auto config = Parse("[websocket]\ncert = \"/ws.crt\"\n", error);
	ASSERT_TRUE(config) << error;
	EXPECT_FALSE(config->websocketSecure);
	EXPECT_EQ("/ws.crt", config->websocketCert);
	EXPECT_EQ("/etc/mediaserver/mcu.key", config->websocketKey);
}

TEST(MediaserverConfig, AnUnknownKeyIsRefusedWithItsPosition)
{
	ExpectRejected("[websocket]\nport = 8100\nporte = 8100\n", "test.toml:3:1: unknown key 'websocket.porte'");
}

TEST(MediaserverConfig, AnUnknownSectionIsRefused)
{
	ExpectRejected("[webscoket]\nport = 8100\n", "unknown section 'webscoket'");
	ExpectRejected("[websocket.server]\n", "unknown section 'websocket.server'");
	ExpectRejected("port = 8080\n", "test.toml:1:1: unknown key 'port'");
}

TEST(MediaserverConfig, AWrongTypeIsRefusedWithItsPosition)
{
	ExpectRejected("[control]\nport = \"8080\"\n", "test.toml:2:8: 'control.port' must be an integer from 1 to 65535");
	ExpectRejected("[media]\nhwaccel = \"no\"\n", "'media.hwaccel' must be true or false");
	ExpectRejected("[network]\npublic_ip = \"203.0.113.12\"\n", "'network.public_ip' must be an array");
	ExpectRejected("[network]\npublic_ip = [\"203.0.113.12\", 4]\n", "test.toml:2:30: 'network.public_ip' must be an array");
	ExpectRejected("control = 8080\n", "'control' must be a section");
}

TEST(MediaserverConfig, AValueOutOfBoundsIsRefused)
{
	ExpectRejected("[control]\nport = 0\n", "'control.port' must be an integer from 1 to 65535");
	ExpectRejected("[control]\nmax_connections = 1\n", "'control.max_connections' must be an integer from 2 to 4096");
	ExpectRejected("[rtmp]\nport = 65536\n", "'rtmp.port'");
	ExpectRejected("[rtp]\nmin_port = 80\n", "'rtp.min_port' must be an integer from 1024 to 65535");
	ExpectRejected("[rtp]\nmin_port = 30000\nmax_port = 20000\n", "test.toml:3:12: 'rtp.max_port' must exceed 'rtp.min_port' by 50 at least");
	ExpectRejected("[rtp]\nmin_port = 65500\n", "'rtp.max_port' must exceed");
	ExpectRejected("[media]\nhwprobe_timeout_secs = 0\n", "'media.hwprobe_timeout_secs'");
	ExpectRejected("[events]\nqueue_expires_secs = -1\n", "'events.queue_expires_secs'");
	ExpectRejected("[tls]\ncert = \"\"\n", "'tls.cert' must be a non-empty string");
}

TEST(MediaserverConfig, AddressesAreChecked)
{
	ExpectRejected("[network]\npublic_ip = [\"a\", \"b\", \"c\"]\n", "at most 2");
	ExpectRejected("[network]\ninternal_ip = [\"10.0.0.300\"]\n", "'network.internal_ip' holds \"10.0.0.300\", which is not an IP address literal");
	ExpectRejected("[network]\ninternal_ip = [\"10.0.0.5\", \"10.0.0.6\"]\n", "two addresses of the same family");
	ExpectRejected("[network]\nnat = \"routeur\"\n", "'network.nat' must be \"auto\" or an IPv4 address literal");
	ExpectRejected("[network]\ndefault_profile = \"public\"\n", "'network.default_profile' must be publicv4");
	ExpectRejected("[network]\nstun_server = \"\"\n", "'network.stun_server' must be a non-empty string");
}

TEST(MediaserverConfig, InterfacesAreChecked)
{
	ExpectRejected("[network]\npublic_if = \"eth0\"\npublic_family = \"ipv6\"\n", "'network.public_family' must be \"v4\", \"v6\" or \"both\"");
	ExpectRejected("[network]\ninternal_if = \"eth1\"\ninternal_family = \"\"\n", "'network.internal_family' must be a non-empty string");
	ExpectRejected("[network]\npublic_family = \"both\"\n", "'network.public_family' needs 'network.public_if'");
	ExpectRejected("[network]\ninternal_family = \"v6\"\n", "'network.internal_family' needs 'network.internal_if'");
}

TEST(MediaserverConfig, TheSpeechClientIsChecked)
{
	ExpectRejected("[speech]\nurl = \"http://speech:9200\"\n", "test.toml:1:1: [speech]");
	ExpectRejected("[speech]\naccount = \"acme\"\n", "[speech]");
}

#ifndef MOTELI
TEST(MediaserverConfig, MoteliIsRefusedWithoutMoteli)
{
	ExpectRejected("[moteli]\nqueue = \"mcu1\"\n", "test.toml:1:1: section 'moteli' needs a mediaserver built with MOTELI=yes");
}
#endif

TEST(MediaserverConfig, ASyntaxErrorHasItsPosition)
{
	std::string error;
	EXPECT_FALSE(Parse("[control]\nport = = 8080\n", error));
	EXPECT_EQ(0u, error.find("test.toml:2:")) << error;
}

TEST(MediaserverConfig, AMissingFileIsNamed)
{
	std::string error;
	EXPECT_FALSE(MediaserverConfig::Load("/nonexistent/mediaserver.toml", error));
	EXPECT_NE(std::string::npos, error.find("/nonexistent/mediaserver.toml")) << error;
}

TEST(MediaserverConfig, ADirectoryIsNotAnEmptyFile)
{
	std::string error;
	EXPECT_FALSE(MediaserverConfig::Load("/tmp", error));
	EXPECT_NE(std::string::npos, error.find("not a regular file")) << error;
}

// The shipped file lists every key, commented with its default: uncommented,
// it must be valid and change nothing.
TEST(MediaserverConfig, TheShippedExampleDocumentsEveryKeyWithItsDefault)
{
	const std::string example = ReadExample();
	ASSERT_FALSE(example.empty()) << MEDIASERVER_TOML_EXAMPLE;

	std::string error;
	ASSERT_TRUE(Parse(example, error)) << error;

	const std::regex commentedKey("^#([a-z_]+ = .*)$", std::regex::multiline);
	const std::string uncommented = std::regex_replace(example, commentedKey, "$1");
	const size_t keys = std::distance(std::sregex_iterator(example.begin(), example.end(), commentedKey), std::sregex_iterator());
	EXPECT_EQ(32u, keys) << "a key is missing from the shipped example";

	auto config = Parse(uncommented, error);
	ASSERT_TRUE(config) << error;
	const MediaserverConfig defaults;
	EXPECT_EQ(defaults.controlPort, config->controlPort);
	EXPECT_EQ(defaults.controlMaxConnections, config->controlMaxConnections);
	EXPECT_EQ(defaults.websocketPort, config->websocketPort);
	EXPECT_EQ(defaults.rtpMinPort, config->rtpMinPort);
	EXPECT_EQ(defaults.rtpMaxPort, config->rtpMaxPort);
	EXPECT_EQ(defaults.stunServer, config->stunServer);
	EXPECT_EQ(defaults.stunCheckSecs, config->stunCheckSecs);
	EXPECT_EQ(defaults.hwaccel, config->hwaccel);
	EXPECT_EQ(defaults.vadPeriodMs, config->vadPeriodMs);
	EXPECT_EQ(defaults.eventQueueExpiresSecs, config->eventQueueExpiresSecs);
	EXPECT_EQ(defaults.tlsCert, config->websocketCert);
}
