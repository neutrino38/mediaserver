/**
 * test_ipv6.cpp — le câblage IPv6 des appelants de la brique IPAddress, et ce
 * que la brique ne voit pas : sockets, STUN, URL, serveurs.
 *
 * La brique elle-même (notations, forme canonique, plages, v4-mapped, zones)
 * est testée dans test_ipaddress.cpp. Ici, chaque appelant a UNE preuve qu'il
 * passe par elle : une table dont au moins une ligne n'est vraie que si le
 * résultat de la brique est réellement consulté (un refus).
 *
 *   §1 SetRemotePort     — Parse puis IsUnicastDestination, `::` pour le latch
 *   §2 SetAnnouncedIp    — résolution, IsAnnounceable, forme canonique
 *   §3 AddICECandidate   — Parse puis IsUnicastDestination
 *   §4 DUAL-STACK        — les sockets RTP et RTCP entendent les deux familles
 *   §5 STUN              — XOR-MAPPED-ADDRESS v6 (RFC 5389 §15.2)
 *   §6 URL               — Endpoint::GetMediaCandidates encadre le littéral v6
 *   §7 DNS               — un nom d'hôte est résolu, la loopback refusée
 *   §8 SERVEURS TCP      — WebSocket et RTMP acceptent un client [::1]
 *
 * GoogleTest n'accepte PAS le caractère ':' dans un nom de suite ou de test :
 * c'est le séparateur de `--gtest_filter`. Le tag « :ipv6 » est donc porté par
 * une CONVENTION DE NOMMAGE en deux parties :
 *
 *   - toute suite de ce fichier est préfixée `IPv6`   -> sélection par filtre ;
 *   - un test préfixé `DISABLED_` est exclu par défaut.
 *
 *   ./tests/runtests --gtest_filter='IPv6*'              # les tests actifs
 *   make -C mcu check-ipv6                               # tous, exclus compris
 *
 * Un seul test reste exclu : IPv6Servers.DISABLED_LeServeurRtmpAccepteUnClientV6.
 * Il passe, mais expose une course de démontage RTMP qui le bloque par
 * intermittence. Un échec d'un test actif est une vraie régression.
 *
 * Deux tests gardent IPv4 et doivent toujours passer :
 * IPv6DualStack.LaSocketRtpEntendToujoursLIPv4 et IPv6Url.LAdresseV4NEstPasEncadree.
 *
 * Adresses employées : exclusivement des plages de DOCUMENTATION ou non routées
 * (2001:db8::/32 RFC 3849, fe80::/10, ff02::), plus la loopback ::1 pour les
 * tests de socket. Aucun paquet ne peut partir vers une machine réelle —
 * `SetRemotePort` déclenche une rafale d'amorçage NAT immédiate.
 */
#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "rtp.h"
#include "rtpsession.h"
#include "rtmpserver.h"
#include "medkit/stunmessage.h"
#include "websocketserver.h"
#include "../src/jsr309/Endpoint.h"
#include "freeport.h"

namespace {

// --- Adresses de test ------------------------------------------------------

// Documentation (RFC 3849) : jamais routée sur l'Internet public.
const char* const kDocV6        = "2001:db8::1";
// Même adresse, forme complète non compressée.
const char* const kDocV6Long    = "2001:0db8:0000:0000:0000:0000:0000:0001";
// Même adresse, casse hexadécimale haute (RFC 4291 : insensible à la casse).
const char* const kDocV6Upper   = "2001:DB8::1";
// Link-local : inutilisable sans identifiant de zone.
const char* const kLinkLocalV6  = "fe80::1";
// Multicast : ne doit JAMAIS devenir une destination unicast RTP.
const char* const kMulticastV6  = "ff02::1";
// IPv4-mapped : le piège dual-stack.
const char* const kMappedPub    = "::ffff:240.0.0.1";        // « publique » (classe E réservée)

// Session RTP minimale, calquée sur test_rtp_latching.cpp.
class StubListener : public RTPSession::Listener
{
public:
	void onFPURequested(RTPSession*) override {}
	void onReceiverEstimatedMaxBitrate(RTPSession*, DWORD) override {}
	void onTempMaxMediaStreamBitrateRequest(RTPSession*, DWORD, DWORD) override {}
};

class Session
{
public:
	Session() : session(MediaFrame::Audio, &listener)
	{
		ok = (session.Init() == 1);
		if (!ok)
			return;
		RTPMap map;
		map[kPayloadType] = kCodec;
		session.SetSendingRTPMap(map);
		session.SetReceivingRTPMap(map);
	}
	~Session() { if (ok) session.End(); }

	// SetRemotePort prend un char* non const : les tests passent par ce tampon.
	int SetRemote(const char* ip, int port)
	{
		char buf[128];
		snprintf(buf, sizeof(buf), "%s", ip);
		return session.SetRemotePort(buf, port);
	}

	bool         ok = false;
	StubListener listener;
	RTPSession   session;

	static constexpr BYTE kPayloadType = 0;   // PCMU
	static constexpr BYTE kCodec       = 0;
};

// Sauvegarde/restaure l'adresse annoncée : elle est STATIQUE et partagée par tout
// le processus de test. Sans cela, un test d'annonce contaminerait les suivants.
class AnnouncedIpGuard
{
public:
	AnnouncedIpGuard()  { saved = RTPSession::GetAnnouncedIp() ? RTPSession::GetAnnouncedIp() : ""; }
	~AnnouncedIpGuard() { if (!saved.empty()) RTPSession::SetAnnouncedIp(saved.c_str()); }
private:
	std::string saved;
};

// Le loopback IPv6 est-il utilisable ici ? (conteneur sans v6 -> SKIP, pas ÉCHEC)
bool HasIPv6Loopback()
{
	int fd = socket(AF_INET6, SOCK_DGRAM, 0);
	if (fd < 0)
		return false;
	sockaddr_in6 addr {};
	addr.sin6_family = AF_INET6;
	addr.sin6_addr   = in6addr_loopback;
	const bool ok = (bind(fd, (sockaddr*)&addr, sizeof(addr)) == 0);
	close(fd);
	return ok;
}

#define REQUIRE_IPV6_LOOPBACK()                                                \
	do {                                                                   \
		if (!HasIPv6Loopback())                                        \
			GTEST_SKIP() << "pas de loopback IPv6 dans cet environnement"; \
	} while (0)

// Connexion TCP en loopback IPv6, avec quelques tentatives (thread d'accept).
int ConnectLoopbackV6(int port)
{
	for (int attempt = 0; attempt < 50; ++attempt)
	{
		int fd = socket(AF_INET6, SOCK_STREAM, 0);
		if (fd < 0)
			return -1;
		sockaddr_in6 addr {};
		addr.sin6_family = AF_INET6;
		addr.sin6_addr   = in6addr_loopback;
		addr.sin6_port   = htons(port);
		if (connect(fd, (sockaddr*)&addr, sizeof(addr)) == 0)
		{
			timeval tv{2, 0};
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
			return fd;
		}
		close(fd);
		usleep(20 * 1000);
	}
	return -1;
}

// ADVERSE — sonder une socket UDP en NON connecté ne prouve RIEN : `sendto` rend
// toujours un succès, même si personne n'écoute (UDP ne rend pas compte). On se
// CONNECTE donc : le noyau remonte alors l'ICMP « port unreachable » du loopback
// sous forme d'ECONNREFUSED au syscall suivant. C'est la seule façon locale de
// distinguer « la socket écoute cette famille » de « le datagramme est parti au
// néant ».
//   family : AF_INET6 ou AF_INET.  Rend true si le port écoute VRAIMENT.
bool PortEcouteVraiment(int family, int port)
{
	const int fd = socket(family, SOCK_DGRAM, 0);
	if (fd < 0)
		return false;

	int ret;
	if (family == AF_INET6)
	{
		sockaddr_in6 to {};
		to.sin6_family = AF_INET6;
		to.sin6_addr   = in6addr_loopback;
		to.sin6_port   = htons(port);
		ret = connect(fd, (sockaddr*)&to, sizeof(to));
	}
	else
	{
		sockaddr_in to {};
		to.sin_family      = AF_INET;
		to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		to.sin_port        = htons(port);
		ret = connect(fd, (sockaddr*)&to, sizeof(to));
	}
	if (ret != 0) { close(fd); return false; }

	// RTP minimal valide (V=2, 12 octets) : la session l'ingère sans répondre.
	BYTE packet[12] = {};
	packet[0] = 0x80;
	if (send(fd, packet, sizeof(packet), 0) != (ssize_t)sizeof(packet))
	{
		close(fd);
		return false;
	}

	// Laisse l'ICMP revenir par le loopback.
	usleep(80 * 1000);

	BYTE scratch[64];
	const ssize_t n = recv(fd, scratch, sizeof(scratch), MSG_DONTWAIT);
	const int err = errno;
	close(fd);

	// ECONNREFUSED  -> personne n'écoutait (ICMP port unreachable)
	// EAGAIN        -> le paquet a été absorbé : quelqu'un écoute
	if (n < 0 && err == ECONNREFUSED)
		return false;
	return true;
}

} // namespace


/* =========================================================================
 * §1 — SetRemotePort. Une adresse illisible ou qui n'est pas une destination
 *      unicast est refusée (rendu 0) ; `::` reste la demande de latch.
 * ========================================================================= */

TEST(IPv6RemotePort, SetRemotePortPasseParIPAddress)
{
	struct Row { const char* name; const char* ip; int port; bool accepted; };
	const Row rows[] = {
		{ "littéral v6",                    kDocV6,          5000, true  },
		{ "v4-mapped",                      kMappedPub,      5000, true  },
		{ "link-local avec zone",           "fe80::1%lo",    5000, true  },
		{ "non spécifiée = demande de latch", "::",          0,    true  },
		{ "notation invalide",              "2001::db8::1",  5000, false },
		{ "multicast",                      kMulticastV6,    5000, false },
		{ "link-local sans zone",           kLinkLocalV6,    5000, false },
		{ "chaîne vide",                    "",              5000, false },
	};
	for (const Row& row : rows)
	{
		SCOPED_TRACE(row.name);
		Session sess;
		if (!sess.ok) GTEST_SKIP() << "pas de paire de ports RTP disponible";
		EXPECT_EQ(row.accepted, sess.SetRemote(row.ip, row.port) != 0) << row.ip;
	}

	Session sess;
	if (!sess.ok) GTEST_SKIP() << "pas de paire de ports RTP disponible";
	EXPECT_EQ(0, sess.session.SetRemotePort(NULL, 5000));
}


/* =========================================================================
 * §2 — SetAnnouncedIp. L'adresse annoncée finit dans la ligne `c=` du SDP :
 *      c'est la chaîne que VOIT le pair. Elle sort canonisée (RFC 5952), une
 *      v4-mapped sort sous sa forme v4, et ce qui n'est pas annonçable est
 *      refusé.
 * ========================================================================= */

TEST(IPv6Announce, SetAnnouncedIpPasseParIPAddress)
{
	struct Row { const char* name; const char* ip; const char* announced; };
	const Row rows[] = {
		{ "littéral v6",               kDocV6,             "2001:db8::1" },
		{ "forme complète compressée", kDocV6Long,         "2001:db8::1" },
		{ "majuscules en minuscules",  kDocV6Upper,        "2001:db8::1" },
		{ "v4-mapped dé-mappée",       "::ffff:192.0.2.1", "192.0.2.1"   },
		{ "loopback",                  "::1",              nullptr },
		{ "multicast",                 kMulticastV6,       nullptr },
		{ "non spécifiée",             "::",               nullptr },
		{ "pas une adresse",           "pas une adresse",  nullptr },
		{ "espace final",              "2001:db8::1 ",     nullptr },
		{ "espace initial",            " 2001:db8::1",     nullptr },
	};
	for (const Row& row : rows)
	{
		SCOPED_TRACE(row.name);
		AnnouncedIpGuard guard;
		if (row.announced)
		{
			ASSERT_TRUE(RTPSession::SetAnnouncedIp(row.ip)) << row.ip;
			EXPECT_STREQ(row.announced, RTPSession::GetAnnouncedIp());
		}
		else
			EXPECT_FALSE(RTPSession::SetAnnouncedIp(row.ip)) << row.ip;
	}
}


/* =========================================================================
 * §3 — ICE / trickle. Un pair WebRTC envoie SYSTÉMATIQUEMENT des candidats v6
 *      quand il en a.
 *
 *      AddICECandidate rend 1 aussi quand il IGNORE un candidat (priorité
 *      inférieure, type non retenu) : un « accepté » ne prouve donc pas que
 *      l'adresse a été lue. Seuls les refus (rendu 0) le prouvent.
 *
 *      PAS DE CROCHETS ICI — et c'est volontaire. Les `[...]` appartiennent à la
 *      syntaxe des URL (RFC 3986 §3.2.2), où ils lèvent l'ambiguïté entre les
 *      « : » de l'adresse et celui qui précède le port. En SDP il n'y a aucune
 *      ambiguïté à lever, parce que les champs sont séparés par des ESPACES :
 *
 *        RFC 8839 §5.1  a=candidate:<fnd> <cmp> <transport> <prio>
 *                                   <connection-address> SP <port> SP typ ...
 *        RFC 4566       c=IN IP6 2001:db8::1
 *
 *      Donc : crochets dans les URL WebSocket (§6), JAMAIS dans une ligne
 *      `candidate:`, `raddr`, ni dans un `c=`.
 * ========================================================================= */

TEST(IPv6Ice, AddICECandidatePasseParIPAddress)
{
	struct Row { const char* name; const char* candidate; bool accepted; };
	const Row rows[] = {
		{ "host v6",              "candidate:1 1 UDP 2130706431 2001:db8::1 5000 typ host", true },
		{ "srflx v6",             "candidate:2 1 UDP 1694498815 2001:db8::2 5002 typ srflx raddr :: rport 0", true },
		{ "link-local avec zone", "candidate:3 1 UDP 2130706431 fe80::1%lo 5004 typ host", true },
		{ "notation invalide",    "candidate:4 1 UDP 2130706431 2001::db8::1 5000 typ host", false },
		{ "multicast",            "candidate:5 1 UDP 2130706431 ff02::1 5000 typ host", false },
	};
	for (const Row& row : rows)
	{
		SCOPED_TRACE(row.name);
		Session sess;
		if (!sess.ok) GTEST_SKIP() << "pas de paire de ports RTP disponible";
		EXPECT_EQ(row.accepted, sess.session.AddICECandidate(row.candidate) != 0);
	}
}


/* =========================================================================
 * §4 — DUAL-STACK. Les sockets RTP et RTCP doivent entendre les deux familles,
 *      et ne pas perdre IPv4 en gagnant IPv6.
 * ========================================================================= */

// RTCP est bindé dans la même boucle que RTP (Init) : les deux sockets doivent
// basculer ensemble, sinon le RTCP reste sourd en v6.
TEST(IPv6DualStack, LesSocketsRtpEtRtcpEcoutentEnIPv6)
{
	REQUIRE_IPV6_LOOPBACK();
	Session sess;
	if (!sess.ok) GTEST_SKIP() << "pas de paire de ports RTP disponible";

	EXPECT_TRUE(PortEcouteVraiment(AF_INET6, sess.session.GetLocalPort())) << "RTP";
	EXPECT_TRUE(PortEcouteVraiment(AF_INET6, sess.session.GetLocalPort() + 1)) << "RTCP";
}

// NON-RÉGRESSION — un pair IPv4 atteint la MÊME socket (c'est tout l'intérêt de
// IPV6_V6ONLY=0 plutôt que deux sockets).
TEST(IPv6DualStack, LaSocketRtpEntendToujoursLIPv4)
{
	Session sess;
	if (!sess.ok) GTEST_SKIP() << "pas de paire de ports RTP disponible";

	EXPECT_TRUE(PortEcouteVraiment(AF_INET, sess.session.GetLocalPort()))
		<< "le dual-stack ne doit pas faire perdre l'IPv4";
}


/* =========================================================================
 * §5 — STUN. RFC 5389 §15.2 : pour IPv6, XOR-MAPPED-ADDRESS porte family=0x02,
 *      une adresse de 16 octets, et le XOR s'étend au magic cookie SUIVI DES 96
 *      BITS DU TRANSACTION ID : 12 octets resteraient sinon en clair.
 * ========================================================================= */

TEST(IPv6Stun, XorMappedAddressV6)
{
	BYTE transId[12];
	for (int i = 0; i < 12; ++i)
		transId[i] = (BYTE)(0xA0 + i);

	STUNMessage msg(STUNMessage::Response, STUNMessage::Binding, transId);

	sockaddr_in6 peer {};
	peer.sin6_family = AF_INET6;
	peer.sin6_port   = htons(5000);
	ASSERT_EQ(1, inet_pton(AF_INET6, kDocV6, &peer.sin6_addr));

	// L'API n'accepte qu'un sockaddr_in* ; elle lit la famille pour la taille.
	msg.AddXorAddressAttribute(reinterpret_cast<sockaddr_in*>(&peer));

	STUNMessage::Attribute* attr = msg.GetAttribute(STUNMessage::Attribute::XorMappedAddress);
	ASSERT_NE(nullptr, attr);
	ASSERT_EQ(20, attr->size)
		<< "RFC 5389 §15.2 : 1 octet réservé + 1 famille + 2 port + 16 adresse";
	EXPECT_EQ(0x02, attr->attr[1]) << "famille IPv6 = 0x02";

	// Adresse XORée avec cookie || transaction ID
	const BYTE cookie[4] = { 0x21, 0x12, 0xA4, 0x42 };
	BYTE expected[16];
	memcpy(expected, &peer.sin6_addr, 16);
	for (int i = 0; i < 4; ++i)  expected[i]     ^= cookie[i];
	for (int i = 0; i < 12; ++i) expected[4 + i] ^= transId[i];

	EXPECT_EQ(0, memcmp(attr->attr + 4, expected, 16))
		<< "les 12 derniers octets doivent être XORés avec le transaction ID";
}


/* =========================================================================
 * §6 — URL et SDP. Un littéral v6 dans une URL s'écrit ENTRE CROCHETS
 *      (RFC 3986 §3.2.2), sinon le « : » du port est indissociable de l'adresse.
 *      C'est la sortie de Endpoint::GetMediaCandidates, publiée telle quelle par
 *      le contrôleur dans son SDP.
 * ========================================================================= */

namespace {

// Construit un Endpoint audio RTP réel et rend l'URL de candidat produite par
// Endpoint::GetMediaCandidates pour l'adresse annoncée courante. Chaîne vide si
// l'endpoint n'a pas pu s'initialiser (pas de ports libres). Le retour de
// GetMediaCandidates est un strdup : libéré ici.
std::string CandidatRtpAudio(Endpoint& ep)
{
	char* url = ep.GetMediaCandidates(MediaFrame::RTP, MediaFrame::Audio);
	if (!url)
		return std::string();
	std::string out(url);
	free(url);
	return out;
}

// Endpoint audio prêt à rendre un candidat.
class EndpointFixture
{
public:
	EndpointFixture() : ep(L"test-ipv6", true, false, false)
	{
		// PIÈGE : Endpoint::Init() rend 0 en cas de SUCCÈS (API historique), pas 1
		// comme RTPSession::Init(). Ne pas tester sa valeur de retour.
		ep.Init();
		RTPMap map;
		map[0] = 0;                     // PCMU
		ep.StartReceiving(MediaFrame::Audio, map);
		ok = true;
	}
	~EndpointFixture() { ep.End(); }

	bool     ok = false;
	Endpoint ep;
};

} // namespace

// ADVERSE — c'est la sortie RÉELLE de GetMediaCandidates qui est vérifiée. Sans
// les crochets, le « : » du port est indissociable de l'adresse. La ligne
// longue vérifie aussi que rien n'est tronqué : avec « wss:// », les crochets et
// « :65535 », l'URL dépasse le `char url[50]` historique.
TEST(IPv6Url, LeLitteralV6EstEncadreParDesCrochets)
{
	struct Row { const char* announced; const char* expected; };
	const Row rows[] = {
		{ kDocV6,                                     "[2001:db8::1]:" },
		{ "2001:0db8:85a3:08d3:1319:8a2e:0370:7344", "[2001:db8:85a3:8d3:1319:8a2e:370:7344]:" },
	};
	for (const Row& row : rows)
	{
		SCOPED_TRACE(row.announced);
		AnnouncedIpGuard guard;
		ASSERT_TRUE(RTPSession::SetAnnouncedIp(row.announced));

		EndpointFixture f;
		if (!f.ok) GTEST_SKIP() << "endpoint RTP non initialisable";

		const std::string url = CandidatRtpAudio(f.ep);
		ASSERT_FALSE(url.empty());
		EXPECT_NE(std::string::npos, url.find(row.expected))
			<< "littéral non encadré, tronqué ou non canonisé. URL obtenue : " << url;
	}
}

// NON-RÉGRESSION — une adresse v4 ne doit surtout PAS être encadrée.
TEST(IPv6Url, LAdresseV4NEstPasEncadree)
{
	AnnouncedIpGuard guard;
	ASSERT_TRUE(RTPSession::SetAnnouncedIp("192.0.2.1"));

	EndpointFixture f;
	if (!f.ok) GTEST_SKIP() << "endpoint RTP non initialisable";

	const std::string url = CandidatRtpAudio(f.ep);
	ASSERT_FALSE(url.empty());
	EXPECT_EQ(std::string::npos, url.find('['))
		<< "une adresse IPv4 ne prend pas de crochets. URL obtenue : " << url;
	EXPECT_NE(std::string::npos, url.find("192.0.2.1:")) << url;
}

/* =========================================================================
 * §7 — DNS. Sur une machine double pile, donner un nom est la seule façon de
 *      laisser le résolveur trancher entre A et AAAA. Les noms SONT résolus, et
 *      le résultat est jugé sur les mêmes critères qu'un littéral : un nom qui
 *      ne mène qu'à la loopback est refusé comme `::1`.
 * ========================================================================= */

TEST(IPv6Dns, PublicIpAccepteUnNomDHote)
{
	char hostname[HOST_NAME_MAX];
	ASSERT_EQ(0, gethostname(hostname, sizeof hostname));

	AnnouncedIpGuard guard;

	if (!RTPSession::SetAnnouncedIp(hostname))
		GTEST_SKIP() << "le nom \"" << hostname << "\" ne donne rien d'annoncable ici";

	EXPECT_TRUE(*RTPSession::GetAnnouncedIp())
		<< "un nom doit être résolu, sinon aucun déploiement nommé n'est possible";

	//... et un nom qui ne mène qu'à la loopback reste refusé, comme le littéral.
	EXPECT_FALSE(RTPSession::SetAnnouncedIp("localhost"))
		<< "annoncer la loopback publie un SDP injoignable, nom ou pas";
}

/* =========================================================================
 * §8 — SERVEURS TCP. WebSocket et RTMP doivent accepter un client IPv6, au
 *      moins en loopback.
 * ========================================================================= */

TEST(IPv6Servers, LeServeurWebSocketAccepteUnClientV6)
{
	REQUIRE_IPV6_LOOPBACK();

	const int port = testnet::FreePort(AF_INET6);
	if (port == 0) GTEST_SKIP() << "pas de port TCP libre";

	WebSocketServer server;
	if (server.Init(port) != 1)
		GTEST_SKIP() << "le serveur WebSocket n'a pas pu écouter";

	const int fd = ConnectLoopbackV6(port);
	const bool connected = (fd >= 0);
	if (connected)
		close(fd);
	server.End();

	EXPECT_TRUE(connected)
		<< "[::1] injoignable : la socket d'écoute n'est pas en AF_INET6";
}

// DÉSACTIVÉ, ET PAS POUR UNE RAISON IPv6 — ce test PASSE : le serveur RTMP
// accepte bien un client [::1]. Mais il expose une course au
// démontage : `RTMPServer::End()` -> `DeleteAllConnections()` ->
// `RTMPConnection::End()` se bloque par intermittence, juste après le
// démarrage du thread d'écriture de la connexion (dernières lignes du log :
// « >Delete all connections », « >End RTMP connection », « -RTMP Write
// Connecttion Thread »). Le blocage ne se reproduit pas sous gdb — Heisenbug de
// synchronisation, réveil perdu au plus probable.
//
// Le test rend ce chemin atteignable, il ne le cause pas. Le laisser dans `make check` y installerait un blocage aléatoire
// d'une suite par ailleurs saine — ce serait payer le prix d'un défaut RTMP
// dans le chantier IPv6. Il reste jouable par `make check-ipv6`.
//
// À REPRENDRE À PART : démontage d'une RTMPConnection dont le pair raccroche
// aussitôt après le TCP.
TEST(IPv6Servers, DISABLED_LeServeurRtmpAccepteUnClientV6)
{
	REQUIRE_IPV6_LOOPBACK();

	const int port = testnet::FreePort(AF_INET6);
	if (port == 0) GTEST_SKIP() << "pas de port TCP libre";

	// NB : RTMPServer::Start()/Stop() sont DÉCLARÉS dans rtmpserver.h mais jamais
	// définis — Init() démarre déjà le Worker d'accept. Ne pas les appeler.
	RTMPServer server;
	if (server.Init(port) != 1)
		GTEST_SKIP() << "le serveur RTMP n'a pas pu écouter";

	const int fd = ConnectLoopbackV6(port);
	const bool connected = (fd >= 0);
	if (connected)
		close(fd);
	server.End();

	EXPECT_TRUE(connected)
		<< "[::1] injoignable : la socket d'écoute n'est pas en AF_INET6";
}
