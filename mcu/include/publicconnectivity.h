#ifndef _PUBLICCONNECTIVITY_H_
#define _PUBLICCONNECTIVITY_H_

#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "addressprofiles.h"
#include "worker.h"

/**
 * Periodic check of the public RTP path ([network] stun_check_secs).
 *
 * For each available public profile, a real RTPSession is opened on that
 * profile (a port of the RTP range, driven by the reactor), sends a STUN
 * Binding Request to [network] stun_server, and compares what the server sees
 * with what our SDP announces. Reference: docs/reference/status-http.md §3.10.
 */
class PublicConnectivity : public Worker
{
public:
	struct Probe
	{
		std::string	profile;
		// ok · unreachable · address-mismatch · port-translated · no-stun-server · error
		std::string	state;
		std::string	reason;		// empty when ok
		std::string	stunServer;	// resolved endpoint, empty if unresolved
		std::string	announcedAddress;
		std::string	mappedAddress;	// as seen by the STUN server
		int		localPort = 0;
		int		mappedPort = 0;
		time_t		checkedAt = 0;
	};

	struct State
	{
		bool			enabled = false;
		int			intervalSecs = 0;
		std::string		stunServer;
		std::vector<Probe>	probes;	// empty until the first pass ends
	};

	// intervalSecs 0: disabled, Start() does nothing.
	PublicConnectivity(const std::string& stunServer, int intervalSecs);
	~PublicConnectivity() override;

	void Start();
	void End();

	State GetState();

	// One pass over the public profiles, on the calling thread.
	void CheckNow();

	static Probe CheckProfile(AddressProfiles::Id id, const std::string& stunServer, time_t now);

private:
	int Run() override;

	const std::string	stunServer;
	const int		intervalSecs;
	std::mutex		mutex;
	std::vector<Probe>	probes;
};

#endif
