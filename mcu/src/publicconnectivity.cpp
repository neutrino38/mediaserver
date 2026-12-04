#include "publicconnectivity.h"

#include <random>

#include "log.h"
#include "rtpsession.h"
#include "stunclient.h"

namespace
{
	// RFC 5389 §7.2.1 retransmissions, as in StunClient.
	const DWORD kTimeoutsMs[] = { 500, 1000, 2000 };

	const AddressProfiles::Id kPublicProfiles[] = { AddressProfiles::PublicV4, AddressProfiles::PublicV6 };
}

PublicConnectivity::PublicConnectivity(const std::string& stunServer, int intervalSecs) :
	stunServer(stunServer),
	intervalSecs(intervalSecs)
{
}

PublicConnectivity::~PublicConnectivity()
{
	End();
}

void PublicConnectivity::Start()
{
	if (intervalSecs <= 0)
	{
		Log("-PublicConnectivity: disabled ([network] stun_check_secs = 0)\n");
		return;
	}
	Log("-PublicConnectivity: STUN check every %d s via %s\n",intervalSecs,stunServer.c_str());
	StartThread();
}

void PublicConnectivity::End()
{
	StopThread();
}

int PublicConnectivity::Run()
{
	while (IsThreadRunning())
	{
		CheckNow();
		wait.WaitSignal(intervalSecs*1000);
	}
	return 0;
}

PublicConnectivity::State PublicConnectivity::GetState()
{
	State state;
	state.enabled		= intervalSecs > 0;
	state.intervalSecs	= intervalSecs;
	state.stunServer	= stunServer;

	std::lock_guard<std::mutex> lock(mutex);
	state.probes = probes;
	return state;
}

void PublicConnectivity::CheckNow()
{
	std::vector<Probe> results;
	for (AddressProfiles::Id id : kPublicProfiles)
		if (AddressProfiles::IsAvailable(id))
			results.push_back(CheckProfile(id,stunServer,time(NULL)));

	std::lock_guard<std::mutex> lock(mutex);
	// Log transitions only: a line per minute and per profile would bury mcu.log.
	for (const Probe& probe : results)
	{
		std::string previous;
		for (const Probe& old : probes)
			if (old.profile == probe.profile)
				previous = old.state;

		if (probe.state == previous)
			Debug("-PublicConnectivity: %s %s\n",probe.profile.c_str(),probe.state.c_str());
		else if (probe.state == "ok")
			Log("-PublicConnectivity: %s ok, seen as %s:%d\n",probe.profile.c_str(),
			    probe.mappedAddress.c_str(),probe.mappedPort);
		else
			Error("-PublicConnectivity: %s %s: %s\n",probe.profile.c_str(),
			      probe.state.c_str(),probe.reason.c_str());
	}
	probes = results;
}

PublicConnectivity::Probe PublicConnectivity::CheckProfile(AddressProfiles::Id id, const std::string& stunServer, time_t now)
{
	Probe probe;
	probe.profile		= AddressProfiles::NameOf(id);
	probe.checkedAt		= now;
	const IPAddress announced = AddressProfiles::AnnouncedAddress(id);
	probe.announcedAddress	= announced.ToString();

	const int family = id == AddressProfiles::PublicV6 ? AF_INET6 : AF_INET;
	IPEndpoint server;
	std::string error;
	if (!StunClient::ParseServer(stunServer.c_str(),server,error,family))
	{
		probe.state  = "no-stun-server";
		probe.reason = error;
		return probe;
	}
	probe.stunServer = server.ToString();

	RTPSession session(MediaFrame::Audio,NULL);
	if (!session.SetAddressProfile(probe.profile.c_str(),error))
	{
		probe.state  = "error";
		probe.reason = error;
		return probe;
	}
	if (!session.Init())
	{
		probe.state  = "error";
		probe.reason = "no RTP port could be opened on " + probe.profile;
		return probe;
	}
	probe.localPort = session.GetLocalPort();

	BYTE transId[12];
	std::random_device random;
	for (size_t i=0; i<sizeof(transId); i++)
		transId[i] = (BYTE)random();

	IPAddress mapped;
	WORD mappedPort = 0;
	bool answered = false;
	for (DWORD timeoutMs : kTimeoutsMs)
	{
		if (!session.SendStunProbe(server,transId))
		{
			probe.state  = "error";
			probe.reason = "cannot send to " + probe.stunServer + " from RTP port " + std::to_string(probe.localPort);
			session.End();
			return probe;
		}
		if ((answered = session.WaitStunProbe(timeoutMs,mapped,mappedPort)))
			break;
	}
	session.End();

	if (!answered)
	{
		probe.state  = "unreachable";
		probe.reason = "no answer from " + probe.stunServer + " to RTP port " + std::to_string(probe.localPort);
		return probe;
	}

	probe.mappedAddress = mapped.ToString();
	probe.mappedPort    = mappedPort;

	if (!(mapped == announced))
	{
		probe.state  = "address-mismatch";
		probe.reason = "the STUN server sees " + probe.mappedAddress + ", the SDP announces " + probe.announcedAddress;
	}
	else if (mappedPort != probe.localPort)
	{
		probe.state  = "port-translated";
		probe.reason = "RTP port " + std::to_string(probe.localPort) + " is seen as " + std::to_string(mappedPort) +
		               ": the announced RTP ports are wrong";
	}
	else
		probe.state = "ok";

	return probe;
}
