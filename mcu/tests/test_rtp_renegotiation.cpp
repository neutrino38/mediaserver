/**
 * test_rtp_renegotiation.cpp — le trou de l'offre/réponse en réception RTP.
 *
 * Une renégociation (re-INVITE, UPDATE) renumérote couramment les payload types
 * dynamiques : Linphone déplace OPUS de 96 à 98, VP8 de 96 à 107. Nous appliquons
 * la nouvelle numérotation dès que nous RÉPONDONS ; l'offreur, lui, ne bascule
 * qu'en RECEVANT cette réponse (RFC 3264 §8). Entre les deux — un aller-retour SIP,
 * plus le temps qu'un B2BUA met à obtenir la réponse de l'autre jambe — ses paquets
 * portent encore l'ANCIEN numéro.
 *
 * Ces paquets étaient jetés. Inaudible en audio, VISIBLE en vidéo : le décodeur perd
 * tout ce qui suit la dernière intra reçue, et l'image reste figée jusqu'à la
 * suivante. Traffic du 2026-08-13 : ~450 ms de vidéo perdue à chaque re-INVITE, et
 * deux cents lignes d'erreur pour le dire.
 *
 * `RTPSession` garde donc la map de réception précédente quelques secondes et s'y
 * rattrape — sous UNE garde, qui est tout l'objet de la seconde suite : le codec de
 * l'ancien numéro doit être ENCORE négocié. Ce qui est réparé est une
 * renumérotation, rien d'autre ; un codec réellement retiré de la négociation reste
 * un rebut.
 *
 * Observation : `onNewStream`, le seul signal PUBLIC qu'un paquet a été accepté —
 * il n'est émis qu'après la résolution du codec, donc jamais pour un paquet jeté.
 * Chaque phase émet donc son propre SSRC. Rien d'interne n'est inspecté (même
 * parti pris que test_rtp_latching.cpp).
 */
#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mutex>
#include <set>

#include "log.h"
#include "medkit/codecs.h"
#include "rtp.h"
#include "rtpsession.h"

namespace {

// Numérotation d'avant et d'après la renégociation, et les codecs en jeu.
const BYTE kOldType = 96;
const BYTE kNewType = 107;

// SSRC : un par phase, puisque c'est l'arrivée d'un SSRC INCONNU sur un paquet
// accepté qui fait signe. Le premier sert d'amorce (il devient le flux par défaut,
// ce qui ne passe pas par le listener) ; les suivants sont les mesures.
const DWORD kPrimingSsrc = 0x11111111;
const DWORD kProbeSsrc   = 0x22222222;
const DWORD kProbe2Ssrc  = 0x33333333;
// Témoin : un paquet accepté envoyé APRÈS celui qu'on observe. La session lit un
// socket, sur un thread, dans l'ordre d'arrivée : quand le témoin est annoncé, le
// paquet précédent a été traité.
const DWORD kWitnessSsrc = 0x44444444;
const DWORD kWitness2Ssrc = 0x55555555;

const int kExpectTimeoutMs = 2000;

// Listener minimal. `onNewStream` N'APPELLE PAS l'implémentation de base : celle-ci
// ré-aiguille le flux par défaut, un effet de bord dont le test n'a que faire.
class CountingListener : public RTPSession::Listener
{
public:
	void onFPURequested(RTPSession*) override {}
	void onReceiverEstimatedMaxBitrate(RTPSession*, DWORD) override {}
	void onTempMaxMediaStreamBitrateRequest(RTPSession*, DWORD, DWORD) override {}
	void onNewStream(RTPSession*, DWORD ssrc, bool receiving) override
	{
		if (!receiving)
			return;
		std::lock_guard<std::mutex> lock(mutex);
		seen.insert(ssrc);
	}

	bool Seen(DWORD ssrc)
	{
		std::lock_guard<std::mutex> lock(mutex);
		return seen.count(ssrc) > 0;
	}

	bool WaitFor(DWORD ssrc)
	{
		for (int waited = 0; waited < kExpectTimeoutMs; waited += 5)
		{
			if (Seen(ssrc))
				return true;
			usleep(5 * 1000);
		}
		return Seen(ssrc);
	}

private:
	std::mutex mutex;
	std::set<DWORD> seen;
};

// Socket UDP en loopback jouant le pair qui émet vers la session.
class Peer
{
public:
	bool Open()
	{
		fd = socket(PF_INET, SOCK_DGRAM, 0);
		if (fd < 0)
			return false;

		sockaddr_in addr;
		memset(&addr, 0, sizeof(addr));
		addr.sin_family      = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port        = 0;   // port éphémère
		return bind(fd, (sockaddr*)&addr, sizeof(addr)) == 0;
	}

	~Peer() { if (fd >= 0) close(fd); }

	// RTP minimal mais valide : V=2, 12 octets d'en-tête, une charge utile quelconque.
	bool Send(int port, BYTE payloadType, DWORD ssrc, WORD seq)
	{
		BYTE packet[20];
		memset(packet, 0, sizeof(packet));
		packet[0] = 0x80;
		packet[1] = (BYTE)(payloadType & 0x7f);
		packet[2] = (BYTE)(seq >> 8); packet[3] = (BYTE)seq;
		packet[8]  = (BYTE)(ssrc >> 24); packet[9]  = (BYTE)(ssrc >> 16);
		packet[10] = (BYTE)(ssrc >> 8);  packet[11] = (BYTE)ssrc;

		sockaddr_in to;
		memset(&to, 0, sizeof(to));
		to.sin_family      = AF_INET;
		to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		to.sin_port        = htons(port);
		return sendto(fd, packet, sizeof(packet), 0, (sockaddr*)&to, sizeof(to)) == (ssize_t)sizeof(packet);
	}

private:
	int fd = -1;
};

// Session vidéo en réception, map de départ {96 -> VP8}.
class VideoSession
{
public:
	VideoSession() : session(MediaFrame::Video, &listener)
	{
		ok = (session.Init() == 1);
		if (!ok)
			return;

		Renegotiate(kOldType, VideoCodec::VP8);
	}

	~VideoSession() { if (ok) session.End(); }

	// Ce que fait StartReceiving à chaque offre/réponse : une nouvelle map de
	// réception, et une seule ligne — c'est là que la précédente devient le repli.
	void Renegotiate(BYTE type, BYTE codec)
	{
		RTPMap map;
		map[type] = codec;
		session.SetReceivingRTPMap(map);
	}

	// Deux entrées, pour distinguer un numéro que la renégociation a changé d'un
	// numéro qu'elle a laissé tel quel.
	void Renegotiate(BYTE type1, BYTE codec1, BYTE type2, BYTE codec2)
	{
		RTPMap map;
		map[type1] = codec1;
		map[type2] = codec2;
		session.SetReceivingRTPMap(map);
	}

	int Port() { return session.GetLocalPort(); }

	// L'amorce devient le flux par défaut sans passer par le listener : un témoin
	// accepté derrière elle prouve qu'elle est traitée.
	void Prime(Peer& peer)
	{
		EXPECT_TRUE(peer.Send(Port(), kOldType, kPrimingSsrc, 1));
		EXPECT_TRUE(peer.Send(Port(), kOldType, kWitnessSsrc, 2));
		ASSERT_TRUE(listener.WaitFor(kWitnessSsrc)) << "l'amorce n'a pas été traitée";
	}

	bool Accepted(Peer& peer, BYTE payloadType, DWORD ssrc, WORD seq)
	{
		EXPECT_TRUE(peer.Send(Port(), payloadType, ssrc, seq));
		return listener.WaitFor(ssrc);
	}

	// Le paquet observé, puis un témoin accepté : une fois le témoin annoncé, le
	// paquet observé ne le sera plus.
	bool Dropped(Peer& peer, BYTE payloadType, DWORD ssrc, WORD seq, BYTE witnessType, DWORD witnessSsrc)
	{
		EXPECT_TRUE(peer.Send(Port(), payloadType, ssrc, seq));
		EXPECT_TRUE(peer.Send(Port(), witnessType, witnessSsrc, (WORD)(seq + 1)));
		EXPECT_TRUE(listener.WaitFor(witnessSsrc)) << "le témoin doit passer";
		return !listener.Seen(ssrc);
	}

	bool ok = false;
	CountingListener listener;
	RTPSession session;
};

TEST(RtpRenegotiation, SalvagesAPacketStillSentWithThePreviousPayloadType)
{
	Peer peer;
	ASSERT_TRUE(peer.Open());

	VideoSession s;
	ASSERT_TRUE(s.ok);

	// Le pair émet, tout va bien : ce premier SSRC devient le flux par défaut.
	s.Prime(peer);

	// Renégociation : MÊME codec, NOUVEAU numéro. Le pair n'a pas encore vu la
	// réponse et continue sur l'ancien.
	s.Renegotiate(kNewType, VideoCodec::VP8);

	EXPECT_TRUE(s.Accepted(peer, kOldType, kProbeSsrc, 3))
		<< "un paquet portant l'ancien numéro d'un codec toujours négocié doit "
		   "être rattrapé, pas jeté : c'est la vidéo de la seconde qui suit le "
		   "re-INVITE";

	// …et la nouvelle numérotation marche évidemment aussi.
	EXPECT_TRUE(s.Accepted(peer, kNewType, kProbe2Ssrc, 4));
}

TEST(RtpRenegotiation, DropsAPayloadTypeWhoseCodecTheRenegotiationRemoved)
{
	Peer peer;
	ASSERT_TRUE(peer.Open());

	VideoSession s;
	ASSERT_TRUE(s.ok);

	s.Prime(peer);

	// Renégociation qui abandonne VP8 pour H.264. Le numéro 96 est connu de la map
	// précédente, mais ce qu'il désigne n'est plus négocié du tout.
	s.Renegotiate(kNewType, VideoCodec::H264);

	// Le témoin est le codec que la renégociation a retenu : lui passe.
	EXPECT_TRUE(s.Dropped(peer, kOldType, kProbeSsrc, 3, kNewType, kProbe2Ssrc))
		<< "un codec retiré de la négociation ne doit PAS repasser par la porte du "
		   "rattrapage : le pair d'en face vient de le refuser";
}

TEST(RtpRenegotiation, RetiresThePreviousMapAsSoonAsThePeerSwitches)
{
	Peer peer;
	ASSERT_TRUE(peer.Open());

	VideoSession s;
	ASSERT_TRUE(s.ok);

	s.Prime(peer);
	s.Renegotiate(kNewType, VideoCodec::VP8);

	// Le pair a reçu la réponse : il émet sous le NOUVEAU numéro, que seule la
	// nouvelle map porte. Le repli n'a plus d'objet.
	ASSERT_TRUE(s.Accepted(peer, kNewType, kProbeSsrc, 3));

	// Un retardataire sous l'ancien numéro n'est donc plus rattrapé — le repli est
	// fermé par la BASCULE, pas seulement par l'expiration de sa borne : sans cela
	// il resterait ouvert cinq secondes après que l'offre/réponse a convergé.
	EXPECT_TRUE(s.Dropped(peer, kOldType, kProbe2Ssrc, 4, kNewType, kWitness2Ssrc))
		<< "le repli doit se refermer dès que le pair a basculé";
}

TEST(RtpRenegotiation, APayloadTypeCommonToBothMapsIsNoProofOfSwitching)
{
	Peer peer;
	ASSERT_TRUE(peer.Open());

	// Audio : la renégociation déplace OPUS de 96 à 98 et laisse PCMU sur 0, comme
	// le fait un re-INVITE de Linphone. C'est le cas qui piège une fermeture naïve.
	CountingListener listener;
	RTPSession session(MediaFrame::Audio, &listener);
	ASSERT_EQ(1, session.Init());

	RTPMap before;
	before[kOldType] = AudioCodec::OPUS;
	before[0]        = AudioCodec::PCMU;
	session.SetReceivingRTPMap(before);

	const int port = session.GetLocalPort();
	auto accepted = [&](BYTE pt, DWORD ssrc, WORD seq) {
		EXPECT_TRUE(peer.Send(port, pt, ssrc, seq));
		return listener.WaitFor(ssrc);
	};

	ASSERT_TRUE(peer.Send(port, kOldType, kPrimingSsrc, 1));
	ASSERT_TRUE(accepted(kOldType, kWitnessSsrc, 2)) << "l'amorce n'a pas été traitée";

	RTPMap after;
	after[98] = AudioCodec::OPUS;   // renuméroté
	after[0]  = AudioCodec::PCMU;   // inchangé
	session.SetReceivingRTPMap(after);

	// PCMU sur 0 : le pair l'émettait déjà AVANT la renégociation, donc ce paquet
	// ne dit rien de ce qu'il a reçu. Fermer le repli là-dessus rouvrirait le trou.
	EXPECT_TRUE(accepted(0, kProbeSsrc, 3));

	EXPECT_TRUE(accepted(kOldType, kProbe2Ssrc, 4))
		<< "OPUS sous son ancien numéro doit encore être rattrapé : rien ne prouve "
		   "que le pair a vu notre réponse";

	session.End();
}

// Non testé ici : l'EXPIRATION du repli (RTP_MAP_FALLBACK_MS, 5 s). Elle demanderait
// soit d'attendre cinq secondes dans la suite, soit une horloge injectable dans
// RTPSession — l'un est trop lent, l'autre est une refonte. La borne est un garde-fou
// contre un pair qui ne bascule jamais, pas le comportement que ces tests protègent.

}  // namespace
