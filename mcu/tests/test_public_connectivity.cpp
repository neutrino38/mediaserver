/**
 * test_public_connectivity.cpp — [network] stun_check_secs.
 *
 * Every probe goes through a real RTPSession and a real STUN server on the
 * loopback (fakestunserver.h). The server can lie about the mapped port or
 * address: that is how the verdicts a test network never produces on demand
 * are reached.
 */
#include <gtest/gtest.h>

#include <ifaddrs.h>

#include <chrono>
#include <thread>

#include <nlohmann/json.hpp>

#include "addressprofiles.h"
#include "fakestunserver.h"
#include "publicconnectivity.h"
#include "rtpsession.h"
#include "statushandler.h"

namespace {

// First address the kernel binds and AddressProfiles accepts as public: a
// loopback is not announceable.
IPAddress FirstAttached(int family)
{
	ifaddrs* list = NULL;
	if (getifaddrs(&list) != 0)
		return IPAddress();

	IPAddress found;
	for (ifaddrs* p = list; p && !found.IsSet(); p = p->ifa_next)
	{
		if (!p->ifa_addr || p->ifa_addr->sa_family != family)
			continue;
		const IPAddress addr = IPAddress::FromSockaddr(p->ifa_addr);
		if (addr.IsAnnounceable())
			found = addr;
	}
	freeifaddrs(list);
	return found;
}

class PublicConnectivityTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		AddressProfiles::Reset();
		local = FirstAttached(AF_INET);
	}
	void TearDown() override { AddressProfiles::Reset(); }

	// Public profile on `local`: the RTP session binds it, the STUN server
	// (bound on it too) sees it.
	bool PublicOn(const IPAddress& address, const char* nat = NULL)
	{
		std::string error;
		if (!address.IsSet())
			return false;
		EXPECT_TRUE(AddressProfiles::AddPublic(address,error)) << error;
		if (nat)
			EXPECT_TRUE(AddressProfiles::SetNat(IPAddress::Parse(nat),error)) << error;
		EXPECT_TRUE(AddressProfiles::Freeze(error)) << error;
		return true;
	}

	static std::string ServerText(const FakeStunServer& server)
	{
		return server.Endpoint().ToString();
	}

	IPAddress local;
};

#define PUBLIC_ON(...) if (!PublicOn(__VA_ARGS__)) GTEST_SKIP() << "no announceable address on this host"

} // namespace

TEST_F(PublicConnectivityTest, ARtpPortSeenAsAnnouncedIsOk)
{
	PUBLIC_ON(local);
	FakeStunServer server(0,local);
	ASSERT_TRUE(server.Start());

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,ServerText(server),1000);

	EXPECT_EQ("ok",probe.state) << probe.reason;
	EXPECT_EQ("publicv4",probe.profile);
	EXPECT_TRUE(probe.reason.empty());
	EXPECT_EQ(local.ToString(),probe.mappedAddress);
	EXPECT_EQ(probe.localPort,probe.mappedPort);
	EXPECT_GE(probe.localPort,(int)RTPSession::GetMinPort()) << "the probe must use the RTP range";
	EXPECT_LE(probe.localPort,(int)RTPSession::GetMaxPort());
	EXPECT_EQ(1000,probe.checkedAt);
	EXPECT_EQ(1,server.Served());
}

// Behind a 1:1 NAT the STUN server sees the NAT address, which is the one
// announced: that is the nominal case, not a mismatch.
TEST_F(PublicConnectivityTest, BehindANatTheAnnouncedAddressIsTheNatOne)
{
	PUBLIC_ON(local,"203.0.113.9");
	FakeStunServer server(0,local);
	server.SeeAs(IPAddress::Parse("203.0.113.9"));
	ASSERT_TRUE(server.Start());

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,ServerText(server),0);

	EXPECT_EQ("ok",probe.state) << probe.reason;
	EXPECT_EQ("203.0.113.9",probe.announcedAddress);
}

TEST_F(PublicConnectivityTest, AnAddressOtherThanTheAnnouncedOneIsAMismatch)
{
	PUBLIC_ON(local,"203.0.113.9");
	FakeStunServer server(0,local);
	ASSERT_TRUE(server.Start());

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,ServerText(server),0);

	EXPECT_EQ("address-mismatch",probe.state);
	EXPECT_EQ(local.ToString(),probe.mappedAddress);
	EXPECT_NE(std::string::npos,probe.reason.find("203.0.113.9")) << probe.reason;
}

// The SDP carries our local RTP port: a NAT that translates it makes every
// announced port wrong, even with the right address.
TEST_F(PublicConnectivityTest, ATranslatedPortIsReported)
{
	PUBLIC_ON(local);
	FakeStunServer server(/*portOffset=*/1000,local);
	ASSERT_TRUE(server.Start());

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,ServerText(server),0);

	EXPECT_EQ("port-translated",probe.state);
	EXPECT_EQ(probe.localPort+1000,probe.mappedPort);
}

TEST_F(PublicConnectivityTest, ASilentServerIsUnreachable)
{
	PUBLIC_ON(local);
	// Bound, never read: nothing answers, and no ICMP error comes back.
	const int fd = socket(AF_INET,SOCK_DGRAM,0);
	const IPEndpoint where = local.To(0);
	ASSERT_EQ(0,bind(fd,where,where.Len()));
	IPEndpoint bound;
	ASSERT_EQ(0,getsockname(fd,bound.Data(),bound.LenPtr()));

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,bound.ToString(),0);
	close(fd);

	EXPECT_EQ("unreachable",probe.state);
	EXPECT_TRUE(probe.mappedAddress.empty());
	EXPECT_NE(std::string::npos,probe.reason.find(std::to_string(probe.localPort))) << probe.reason;
}

TEST_F(PublicConnectivityTest, AServerWithoutAddressInTheFamilyIsNoStunServer)
{
	PUBLIC_ON(local);

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV4,"[2001:db8::1]:3478",0);

	EXPECT_EQ("no-stun-server",probe.state);
	EXPECT_EQ(0,probe.localPort) << "no RTP session without a server to ask";
}

TEST_F(PublicConnectivityTest, PublicV6IsProbedInV6)
{
	const IPAddress v6 = FirstAttached(AF_INET6);
	PUBLIC_ON(v6);
	FakeStunServer server(0,v6);
	ASSERT_TRUE(server.Start());

	const PublicConnectivity::Probe probe = PublicConnectivity::CheckProfile(AddressProfiles::PublicV6,ServerText(server),0);

	EXPECT_EQ("ok",probe.state) << probe.reason;
	EXPECT_EQ(v6.ToString(),probe.mappedAddress);
}

// publicv6 is unavailable here: it is not probed.
TEST_F(PublicConnectivityTest, OnlyAvailablePublicProfilesAreProbed)
{
	PUBLIC_ON(local);
	FakeStunServer server(0,local);
	ASSERT_TRUE(server.Start());

	PublicConnectivity connectivity(ServerText(server),60);
	connectivity.CheckNow();

	const PublicConnectivity::State state = connectivity.GetState();
	ASSERT_EQ(1u,state.probes.size());
	EXPECT_EQ("publicv4",state.probes[0].profile);
}

TEST_F(PublicConnectivityTest, DisabledItNeverProbes)
{
	PUBLIC_ON(local);
	FakeStunServer server(0,local);
	ASSERT_TRUE(server.Start());

	PublicConnectivity connectivity(ServerText(server),0);
	connectivity.Start();
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	connectivity.End();

	EXPECT_EQ(0,server.Served());
	EXPECT_FALSE(connectivity.GetState().enabled);
}

TEST_F(PublicConnectivityTest, EnabledItProbesAtStartThenStopsCleanly)
{
	PUBLIC_ON(local);
	FakeStunServer server(0,local);
	ASSERT_TRUE(server.Start());

	PublicConnectivity connectivity(ServerText(server),3600);
	connectivity.Start();
	for (int i=0; i<50 && connectivity.GetState().probes.empty(); i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(100));

	const auto begin = std::chrono::steady_clock::now();
	connectivity.End();
	EXPECT_LT(std::chrono::steady_clock::now()-begin,std::chrono::seconds(1)) << "End must not wait for the interval";

	ASSERT_EQ(1u,connectivity.GetState().probes.size());
	EXPECT_EQ("ok",connectivity.GetState().probes[0].state);
}

/* ------------------------ /status/general ------------------------ */

TEST_F(PublicConnectivityTest, TheStatusSaysWhenTheCheckIsOff)
{
	PublicConnectivity connectivity("stun.example.net",0);
	StatusHandler handler(NULL,NULL,0,60,NULL,&connectivity);
	StatusHandler::Info info;
	handler.Collect(info,0);

	const nlohmann::json block = nlohmann::json::parse(StatusHandler::RenderJSON(info))["network"]["publicConnectivity"];
	EXPECT_FALSE(block["enabled"].get<bool>());
	EXPECT_TRUE(block["ok"].is_null()) << "off is not down";
	EXPECT_TRUE(block["probes"].empty());
	EXPECT_NE(std::string::npos,StatusHandler::RenderText(info).find("stun_check_secs = 0"));
}

TEST_F(PublicConnectivityTest, TheStatusPublishesEachProbe)
{
	PUBLIC_ON(local);
	FakeStunServer server(/*portOffset=*/1000,local);
	ASSERT_TRUE(server.Start());

	PublicConnectivity connectivity(ServerText(server),60);
	StatusHandler handler(NULL,NULL,0,60,NULL,&connectivity);
	StatusHandler::Info info;

	handler.Collect(info,0);
	nlohmann::json block = nlohmann::json::parse(StatusHandler::RenderJSON(info))["network"]["publicConnectivity"];
	EXPECT_TRUE(block["enabled"].get<bool>());
	EXPECT_TRUE(block["ok"].is_null()) << "not checked yet is not down";
	EXPECT_NE(std::string::npos,StatusHandler::RenderText(info).find("premier controle"));

	connectivity.CheckNow();
	handler.Collect(info,0);
	block = nlohmann::json::parse(StatusHandler::RenderJSON(info))["network"]["publicConnectivity"];

	EXPECT_FALSE(block["ok"].get<bool>());
	EXPECT_EQ(60,block["intervalSecs"].get<int>());
	ASSERT_EQ(1u,block["probes"].size());
	const nlohmann::json probe = block["probes"][0];
	EXPECT_EQ("publicv4",probe["profile"]);
	EXPECT_EQ("port-translated",probe["state"]);
	EXPECT_EQ(probe["localPort"].get<int>()+1000,probe["mappedPort"].get<int>());
	EXPECT_EQ(local.ToString(),probe["mappedAddress"]);
	EXPECT_NE(std::string::npos,StatusHandler::RenderText(info).find("port-translated"));
}
