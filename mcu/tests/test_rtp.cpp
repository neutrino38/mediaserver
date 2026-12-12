/**
 * test_rtp.cpp — l'en-tête RTP (rtp.h) : capture réelle, aller-retour, et
 * paquets qui mentent.
 *
 * - Capture : une FIXTURE pcap versionnée (`tests/fixtures/rtp_rtcp.pcap`,
 *   trafic RTP/RTCP extrait de `record.pcap`) rejoue chaque datagramme UDP à
 *   travers `RTPPacket` et `RTCPCompoundPacket`. Son chemin est injecté par
 *   -DTEST_PCAP_FILE (make check TEST_PCAP=/chemin) ; absente, le test est
 *   sauté.
 * - Aller-retour : construire, sérialiser, relire.
 * - Suite adverse (chantier 5) : un en-tête RTP décrit sa propre longueur
 *   (douze octets, quatre par CSRC, une extension jusqu'à 262 140 octets), et
 *   rien ne la garantit contre la taille du datagramme. La longueur du média
 *   se calcule par `taille - longueur d'en-tête` : accepté, un paquet menteur
 *   la ferait passer sous zéro. Le paquet menteur est rejeté ; un paquet
 *   honnête, extension comprise, reste décodé.
 *
 *     ./tests/runtests --gtest_filter='Rtp*'
 */
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <new>
#include <vector>

#include "guardedbuffer.h"
#include "rtp.h"

#ifndef TEST_PCAP_FILE
#define TEST_PCAP_FILE "tests/fixtures/rtp_rtcp.pcap"
#endif

namespace {

// --- Lecteur pcap minimal (format classique, link-type Ethernet) -------------
class PcapReader
{
public:
	bool Open(const char* path)
	{
		f = fopen(path, "rb");
		if (!f)
			return false;
		BYTE gh[24];
		if (fread(gh, 1, 24, f) != 24)
			return false;
		uint32_t magic;
		memcpy(&magic, gh, 4);
		if (magic == 0xa1b2c3d4)
			swap = false;
		else if (magic == 0xd4c3b2a1)
			swap = true;
		else
			return false; // pas un pcap classique (pcapng ?)
		linktype = Read32(gh + 20);
		return true;
	}

	~PcapReader() { if (f) fclose(f); }

	uint32_t LinkType() const { return linktype; }

	// Lit le prochain paquet dans `out`. false en fin de fichier.
	bool Next(std::vector<BYTE>& out)
	{
		BYTE rh[16];
		if (fread(rh, 1, 16, f) != 16)
			return false;
		uint32_t inclLen = Read32(rh + 8);
		if (inclLen == 0 || inclLen > 262144)
			return false;
		out.resize(inclLen);
		return fread(out.data(), 1, inclLen, f) == inclLen;
	}

private:
	uint32_t Read32(const BYTE* p) const
	{
		uint32_t v;
		memcpy(&v, p, 4);
		if (swap)
			v = __builtin_bswap32(v);
		return v;
	}

	FILE* f = nullptr;
	bool swap = false;
	uint32_t linktype = 0;
};

// Extrait le payload UDP d'une trame Ethernet/IPv4. false si ce n'est pas de l'UDP.
bool ExtractUdpPayload(const BYTE* frame, DWORD len, const BYTE*& payload, DWORD& plen)
{
	if (len < 14)
		return false;
	DWORD off = 12;
	WORD ethertype = (frame[off] << 8) | frame[off + 1];
	off += 2;
	// VLAN 802.1Q : saute la balise (jusqu'à deux niveaux).
	for (int i = 0; i < 2 && ethertype == 0x8100; ++i)
	{
		if (len < off + 4)
			return false;
		ethertype = (frame[off + 2] << 8) | frame[off + 3];
		off += 4;
	}
	if (ethertype != 0x0800) // IPv4 seulement
		return false;
	if (len < off + 20)
		return false;
	const BYTE* ip = frame + off;
	if ((ip[0] >> 4) != 4)
		return false;
	DWORD ihl = (ip[0] & 0x0F) * 4;
	if (ihl < 20 || len < off + ihl + 8)
		return false;
	if (ip[9] != 17) // UDP
		return false;
	const BYTE* udp = ip + ihl;
	DWORD udpLen = (udp[4] << 8) | udp[5];
	if (udpLen < 8)
		return false;
	payload = udp + 8;
	DWORD declared = udpLen - 8;
	DWORD remaining = len - (off + ihl + 8);
	plen = declared < remaining ? declared : remaining; // tronqué à la capture
	return plen > 0;
}

} // namespace

TEST(RtpRtcp, ParseRealCapture)
{
	PcapReader pcap;
	if (!pcap.Open(TEST_PCAP_FILE))
		GTEST_SKIP() << "Fixture pcap absente/illisible : " << TEST_PCAP_FILE;
	ASSERT_EQ(pcap.LinkType(), 1u) << "link-type attendu : Ethernet (1)";

	unsigned rtpCount = 0, rtcpCount = 0, otherCount = 0;
	unsigned srCount = 0, rrCount = 0, rtcpSubPackets = 0;

	// Enregistrement ORDONNÉ (par ordre d'arrivée) de chaque flux RTP, par SSRC :
	// on garde seq/timestamp/payload-type pour vérifier la cohérence d'un vrai flux.
	struct RtpRec { WORD seq; DWORD ts; BYTE pt; };
	std::map<DWORD, std::vector<RtpRec>> streamBySsrc;

	std::vector<BYTE> frame;
	while (pcap.Next(frame))
	{
		const BYTE* payload = nullptr;
		DWORD plen = 0;
		if (!ExtractUdpPayload(frame.data(), frame.size(), payload, plen))
			continue;

		// RTCP d'abord (types 200-206), sinon RTP (version 2), sinon bruit.
		if (RTCPCompoundPacket::IsRTCP((BYTE*)payload, plen))
		{
			RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse((BYTE*)payload, plen);
			ASSERT_NE(rtcp, nullptr) << "IsRTCP vrai mais Parse a échoué";
			EXPECT_GT(rtcp->GetPacketCount(), 0u);
			for (DWORD i = 0; i < rtcp->GetPacketCount(); ++i)
			{
				RTCPPacket* p = rtcp->GetPacket(i);
				ASSERT_NE(p, nullptr);
				++rtcpSubPackets;
				if (p->GetType() == RTCPPacket::SenderReport)
					++srCount;
				else if (p->GetType() == RTCPPacket::ReceiverReport)
					++rrCount;
			}
			delete rtcp;
			++rtcpCount;
		}
		else if (plen >= 12 && (payload[0] >> 6) == 2 && plen <= 1700)
		{
			RTPPacket rtp(MediaFrame::Audio, (BYTE*)payload, plen);
			// Le filtre « version==2 » attrape quelques faux positifs (paquets non-RTP
			// dont le 1er octet commence par 0b10) : si l'en-tête calculé (CC/extension)
			// déborde du datagramme, ce n'est pas du RTP bien formé -> compté à part.
			if (rtp.GetRTPHeaderLen() > plen)
			{
				++otherCount;
				continue;
			}
			// Décodage d'en-tête RTP bien formé : contrôles par paquet.
			EXPECT_EQ(rtp.GetVersion(), 2);
			EXPECT_LT(rtp.GetType(), 128u);                  // payload type sur 7 bits
			EXPECT_GE(rtp.GetRTPHeaderLen(), 12u);           // en-tête RTP fixe minimal
			streamBySsrc[rtp.GetSSRC()].push_back(
				{rtp.GetSeqNum(), rtp.GetTimestamp(), (BYTE)rtp.GetType()});
			++rtpCount;
		}
		else
			++otherCount;
	}

	// --- Assertions globales sur la capture ---------------------------------
	printf("[rtp/rtcp] RTP=%u RTCP=%u (sous-paquets=%u, SR=%u, RR=%u) autres=%u SSRC=%zu\n",
	       rtpCount, rtcpCount, rtcpSubPackets, srCount, rrCount, otherCount, streamBySsrc.size());

	EXPECT_GT(rtpCount, 100u)  << "trop peu de paquets RTP décodés";
	EXPECT_GE(rtcpCount, 5u)   << "trop peu de paquets composés RTCP décodés";
	EXPECT_GT(srCount + rrCount, 0u) << "aucun rapport RTCP (SR/RR) décodé";
	ASSERT_FALSE(streamBySsrc.empty());

	// --- Cohérence du flux RTP le plus actif --------------------------------
	// On analyse le SSRC le plus fourni : un vrai flux RTP doit avoir un payload
	// type constant, des numéros de séquence qui avancent (avec gestion du
	// bouclage 16 bits) et des timestamps non décroissants dans la grande majorité.
	DWORD busiest = 0; size_t best = 0;
	for (auto& kv : streamBySsrc)
		if (kv.second.size() > best) { best = kv.second.size(); busiest = kv.first; }
	const std::vector<RtpRec>& s = streamBySsrc[busiest];
	ASSERT_GT(s.size(), 50u) << "flux RTP dominant trop court pour être analysé";

	// (a) payload type unique sur tout le flux
	for (const RtpRec& r : s)
		EXPECT_EQ(r.pt, s[0].pt) << "payload type incohérent dans le flux SSRC dominant";

	// (b) séquences en avant + timestamps non décroissants (majoritaires)
	unsigned seqForward = 0, tsNonDecr = 0;
	for (size_t i = 1; i < s.size(); ++i)
	{
		WORD d = (WORD)(s[i].seq - s[i - 1].seq); // arithmétique 16 bits (bouclage)
		if (d >= 1 && d < 1000)
			++seqForward;
		if ((DWORD)(s[i].ts - s[i - 1].ts) < 0x80000000u) // pas de recul (mod 2^32)
			++tsNonDecr;
	}
	size_t steps = s.size() - 1;
	EXPECT_GT(seqForward, steps * 9 / 10)
		<< "les numéros de séquence RTP ne progressent pas régulièrement";
	EXPECT_GT(tsNonDecr, steps * 9 / 10)
		<< "les timestamps RTP reculent trop souvent";
}

// ===========================================================================
// Tests RTP AUTONOMES (sans pcap) : round-trip de l'en-tête RTP dans l'esprit
// des autres suites (build -> GetData/GetSize -> re-parse). Ils exercent
// directement RTPPacket sans dépendre de la capture.
// ===========================================================================
TEST(Rtp, HeaderRoundTrip)
{
	BYTE media[64];
	for (int i = 0; i < 64; ++i) media[i] = (BYTE)(0x30 + i);

	DWORD codec = 0; // variable (pas une constante pointeur nul) -> lève l'ambiguïté
	RTPPacket in(MediaFrame::Audio, codec, (DWORD)96);
	in.SetSeqNum(0x1234);
	in.SetTimestamp(0xDEADBEEF);
	in.SetSSRC(0xCAFEBABE);
	in.SetMark(true);
	ASSERT_TRUE(in.SetPayload(media, sizeof(media)));

	// Sérialisation sur le fil = en-tête (12 o) + payload.
	EXPECT_EQ(in.GetRTPHeaderLen(), 12u);
	EXPECT_EQ(in.GetSize(), 12u + sizeof(media));

	// Re-parse depuis les octets bruts.
	RTPPacket out(MediaFrame::Audio, in.GetData(), in.GetSize());
	EXPECT_EQ(out.GetVersion(), 2);
	EXPECT_EQ(out.GetType(), 96u);
	EXPECT_EQ(out.GetSeqNum(), 0x1234);
	EXPECT_EQ(out.GetTimestamp(), 0xDEADBEEFu);
	EXPECT_EQ(out.GetSSRC(), 0xCAFEBABEu);
	EXPECT_TRUE(out.GetMark());
	ASSERT_EQ(out.GetMediaLength(), sizeof(media));
	EXPECT_EQ(0, memcmp(out.GetMediaData(), media, sizeof(media)));

	// Accès statiques sur le buffer brut (utilisés par le démultiplexage RTP).
	EXPECT_EQ(RTPPacket::GetType(in.GetData()), 96);
	EXPECT_EQ(RTPPacket::GetSSRC(in.GetData()), 0xCAFEBABEu);
}

TEST(Rtp, SeqAndTimestampWrap)
{
	// Valeurs limites : bouclage 16 bits de la séquence et 32 bits du timestamp.
	DWORD codec = 0;
	for (auto pt : {(DWORD)0, (DWORD)8, (DWORD)127})
	{
		RTPPacket in(MediaFrame::Video, codec, pt);
		in.SetSeqNum(0xFFFF);
		in.SetTimestamp(0xFFFFFFFF);
		in.SetMark(false);
		BYTE b = 0xAB;
		ASSERT_TRUE(in.SetPayload(&b, 1));

		RTPPacket out(MediaFrame::Video, in.GetData(), in.GetSize());
		EXPECT_EQ(out.GetType(), pt);
		EXPECT_EQ(out.GetSeqNum(), 0xFFFF);
		EXPECT_EQ(out.GetTimestamp(), 0xFFFFFFFFu);
		EXPECT_FALSE(out.GetMark());
		ASSERT_EQ(out.GetMediaLength(), 1u);
		EXPECT_EQ(out.GetMediaData()[0], 0xAB);
	}
}

// ===========================================================================
// Tests ADVERSES : paquets RTP/RTCP volontairement cassés. On vérifie que les
// parseurs ne crashent pas (utile sous ASAN) et exposent de quoi détecter la
// malformation. Les octets fautifs restent DANS le buffer fourni pour un
// comportement déterministe (pas de lecture au-delà des données passées).
// ===========================================================================

namespace {

// En-tête RTP minimal bien formé (12 octets) : V=2, P=0, X=0, CC=0.
std::vector<BYTE> MakeRtpHeader(BYTE pt, WORD seq, DWORD ts, DWORD ssrc)
{
	std::vector<BYTE> b(12, 0);
	b[0] = 0x80;                       // V=2
	b[1] = (BYTE)(pt & 0x7F);          // M=0, PT
	b[2] = (BYTE)(seq >> 8);  b[3] = (BYTE)seq;
	b[4] = (BYTE)(ts >> 24);  b[5] = (BYTE)(ts >> 16);
	b[6] = (BYTE)(ts >> 8);   b[7] = (BYTE)ts;
	b[8] = (BYTE)(ssrc >> 24); b[9]  = (BYTE)(ssrc >> 16);
	b[10] = (BYTE)(ssrc >> 8); b[11] = (BYTE)ssrc;
	return b;
}

} // namespace

// En-tête exact sans payload : cas limite bien formé (longueur média = 0).
TEST(RtpAdversarial, HeaderOnlyNoPayload)
{
	std::vector<BYTE> b = MakeRtpHeader(0, 100, 200, 300);
	RTPPacket rtp(MediaFrame::Audio, b.data(), b.size());
	EXPECT_EQ(rtp.GetVersion(), 2);
	EXPECT_EQ(rtp.GetRTPHeaderLen(), 12u);
	EXPECT_EQ(rtp.GetMediaLength(), 0u);
}

// ===========================================================================
// Suite adverse de l'en-tête RTP
// ===========================================================================

namespace {

// En-tête RTP minimal : V=2, pas de padding, X/cc paramétrables.
void PushRtpHeader(std::vector<BYTE>& out, bool extension, BYTE cc, BYTE pt = 96)
{
	out.push_back(0x80 | (extension ? 0x10 : 0x00) | (cc & 0x0F));
	out.push_back(pt);
	out.push_back(0x00); out.push_back(0x01); //seq
	out.push_back(0x00); out.push_back(0x00); out.push_back(0x00); out.push_back(0x64); //ts
	out.push_back(0xDE); out.push_back(0xAD); out.push_back(0xBE); out.push_back(0xEF); //ssrc
}

} // namespace

// ---------------------------------------------------------------------------
// Ce que le paquet annonce doit tenir dans ce qui a été reçu
// ---------------------------------------------------------------------------

TEST(RtpHeader, UnPaquetSansCsrcNiExtensionEstLuNormalement)
{
	std::vector<BYTE> pkt;
	PushRtpHeader(pkt, false, 0);
	for (int i = 0; i < 10; ++i)
		pkt.push_back(0xAA);

	RTPTimedPacket packet(MediaFrame::Video, pkt.data(), pkt.size());
	EXPECT_TRUE(packet.IsValid());
	EXPECT_EQ(12u, packet.GetRTPHeaderLen());
	EXPECT_EQ(10u, packet.GetMediaLength());
	EXPECT_EQ(0xDEADBEEFu, packet.GetSSRC());
}

// Chaque ligne annonce plus qu'elle ne porte. Accepté, le paquet calculerait
// la longueur de son média par `taille - longueur d'en-tête`, sous zéro.
TEST(RtpHeader, UnPaquetMenteurEstRejeteSansTailleAbsurde)
{
	struct Liar { const char* name; std::vector<BYTE> bytes; };
	const Liar cases[] = {
		{ "cc=15 : 60 octets de CSRC réclamés, aucun porté", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, false, 15);
			return p; }() },
		{ "X=1 sans la place d'un en-tête d'extension", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, true, 0);
			return p; }() },
		{ "extension de 1024 mots dans 20 octets", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, true, 0);
			p.insert(p.end(), { 0xBE, 0xDE, 0x04, 0x00, 0, 0, 0, 0 });
			return p; }() },
		// Le tampon interne du paquet fait 1700 octets.
		{ "datagramme de 4096 octets", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, false, 0);
			p.resize(4096, 0x5A);
			return p; }() },
		{ "datagramme de 8 octets, plus court que l'en-tête fixe",
			{ 0x80, 96, 0, 1, 0, 0, 0, 0 } },
		{ "P=1, un bourrage de 7 octets dans 2 de charge", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, false, 0);
			p[0] |= 0x20;
			p.insert(p.end(), { 0xAA, 0x07 });
			return p; }() },
		{ "P=1, un compte de bourrage nul", [] {
			std::vector<BYTE> p;
			PushRtpHeader(p, false, 0);
			p[0] |= 0x20;
			p.insert(p.end(), { 0xAA, 0x00 });
			return p; }() },
	};

	for (const Liar& c : cases)
	{
		SCOPED_TRACE(c.name);
		std::vector<BYTE> bytes = c.bytes;
		RTPTimedPacket packet(MediaFrame::Video, bytes.data(), bytes.size());
		EXPECT_FALSE(packet.IsValid());
		EXPECT_EQ(0u, packet.GetMediaLength());
	}
}

// ---------------------------------------------------------------------------
// Le bourrage (RFC 3550 §5.1) : P=1, le dernier octet compte les octets de
// bourrage, lui compris. Les sondes de débit WebRTC sont des paquets
// entièrement en bourrage sur le SSRC média : sans retrait, leurs zéros
// entrent au dépaquetiseur comme du média et corrompent l'image.
// ---------------------------------------------------------------------------

// P=1 : le bourrage ne fait pas partie de la charge utile.
TEST(RtpHeader, LeBourrageEstRetireDeLaChargeUtile)
{
	std::vector<BYTE> pkt;
	PushRtpHeader(pkt, false, 0);
	pkt[0] |= 0x20;                           //P=1
	for (int i = 0; i < 4; ++i)
		pkt.push_back(0xAA);                  //média
	pkt.push_back(0x00); pkt.push_back(0x00); //bourrage
	pkt.push_back(0x03);                      //compte, lui compris

	RTPTimedPacket packet(MediaFrame::Video, pkt.data(), pkt.size());
	ASSERT_TRUE(packet.IsValid());
	EXPECT_EQ(4u, packet.GetMediaLength());
}

// Une sonde de débit : P=1 et RIEN d'autre que du bourrage. Le paquet est
// valide (il compte pour la séquence et l'estimateur) mais son média est vide.
TEST(RtpHeader, UnPaquetDeBourrageSeulEstValideEtVide)
{
	std::vector<BYTE> pkt;
	PushRtpHeader(pkt, false, 0);
	pkt[0] |= 0x20;
	for (int i = 0; i < 219; ++i)
		pkt.push_back(0x00);
	pkt.push_back(220);                       //tout le paquet est du bourrage

	RTPTimedPacket packet(MediaFrame::Video, pkt.data(), pkt.size());
	ASSERT_TRUE(packet.IsValid());
	EXPECT_EQ(0u, packet.GetMediaLength());
}

// ---------------------------------------------------------------------------
// Le décodage des extensions
// ---------------------------------------------------------------------------

// Une extension honnête (audio level, RFC 6464) reste décodée.
TEST(RtpHeader, UneExtensionHonneteEstToujoursDecodee)
{
	std::vector<BYTE> pkt;
	PushRtpHeader(pkt, true, 0);
	pkt.push_back(0xBE); pkt.push_back(0xDE); //profil
	pkt.push_back(0x00); pkt.push_back(0x01); //1 mot d'extension
	pkt.push_back(0x10);                      //id=1, len=0 (1 octet)
	pkt.push_back(0x80 | 42);                 //vad=1, niveau=42
	pkt.push_back(0x00); pkt.push_back(0x00); //padding
	for (int i = 0; i < 4; ++i)
		pkt.push_back(0xAA);                  //média

	RTPTimedPacket packet(MediaFrame::Audio, pkt.data(), pkt.size());
	ASSERT_TRUE(packet.IsValid());
	EXPECT_EQ(4u, packet.GetMediaLength());

	RTPMap extMap;
	extMap[1] = RTPPacket::HeaderExtension::SSRCAudioLevel;
	packet.ProcessExtensions(extMap);

	EXPECT_TRUE(packet.HasAudioLevel());
	EXPECT_TRUE(packet.GetVAD());
	EXPECT_EQ(42, packet.GetLevel());
}

// Le paquet est construit DANS un tampon dont la fin touche une page interdite :
// tout parcours d'extension qui dépasse le tampon interne du paquet tue le fork.
TEST(RtpHeader, LeDecodageDExtensionNeSortPasDuPaquet)
{
	std::vector<BYTE> pkt;
	PushRtpHeader(pkt, true, 0);
	pkt.push_back(0xBE); pkt.push_back(0xDE);
	pkt.push_back(0xFF); pkt.push_back(0xFF); //65535 mots annoncés (256 Ko)
	pkt.push_back(0x10); pkt.push_back(0x80);
	pkt.push_back(0x00); pkt.push_back(0x00);

	//Arrondi à 8 pour que l'objet, place au ras de la page de garde, reste aligne.
	const size_t objectSize = (sizeof(RTPTimedPacket) + 7) & ~(size_t)7;
	GuardedBuffer guarded(NULL, objectSize);
	ASSERT_TRUE(guarded.IsValid());

	EXPECT_EXIT({
		RTPTimedPacket* packet = new (guarded.data())
			RTPTimedPacket(MediaFrame::Audio, pkt.data(), pkt.size());
		RTPMap extMap;
		extMap[1] = RTPPacket::HeaderExtension::SSRCAudioLevel;
		//Sur un paquet rejeté, ceci ne doit rien parcourir du tout.
		packet->ProcessExtensions(extMap);
		packet->~RTPTimedPacket();
		_exit(0);
	}, ::testing::ExitedWithCode(0), "");
}
