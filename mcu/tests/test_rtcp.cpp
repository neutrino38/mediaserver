/**
 * test_rtcp.cpp — suite ADVERSE du parseur RTCP (chantier 5, cf.
 * network_parsers_hardening_plan.md).
 *
 * RTCP arrive par UDP, avant toute authentification quand SRTP n'est pas armé :
 * n'importe qui capable d'émettre vers le port média fait exécuter ce code. Les
 * paquets ci-dessous sont donc construits pour MENTIR — un en-tête qui annonce
 * plus long qu'il n'est, un compteur de rapports plus grand que la place
 * disponible, une longueur qui, soustraite, passe sous zéro.
 *
 * Deux registres, complémentaires :
 *  - le parseur doit REFUSER (retour 0 / NULL / aucun champ inventé) ;
 *  - il ne doit pas lire UN SEUL octet au-delà du datagramme. C'est ce que
 *    prouve GuardedBuffer (page de garde, cf. tests/guardedbuffer.h) : le
 *    parsing tourne dans un fork (EXPECT_EXIT), et un débordement d'un octet
 *    tue ce fork au lieu de passer inaperçu.
 *
 * Toute la suite est nommée Rtcp* pour rester filtrable :
 *     ./tests/runtests --gtest_filter='Rtcp*'
 */
#include <gtest/gtest.h>

#include <vector>

#include "guardedbuffer.h"
#include "rtp.h"

namespace {

// --- Fabrique de paquets RTCP ------------------------------------------------
//
// En-tête commun RFC 3550 : V=2, P, count(5b) | PT | longueur en mots de 32
// bits MOINS UN. La longueur est celle qu'on ANNONCE ; la taille réellement
// remise au parseur est celle du vecteur — c'est tout l'objet de la suite que
// les deux ne coïncident pas.
void PushHeader(std::vector<BYTE>& out, BYTE count, BYTE pt, WORD lengthWords)
{
	out.push_back(0x80 | (count & 0x1F));
	out.push_back(pt);
	out.push_back(lengthWords >> 8);
	out.push_back(lengthWords & 0xFF);
}

void Push32(std::vector<BYTE>& out, DWORD value)
{
	out.push_back(value >> 24);
	out.push_back((value >> 16) & 0xFF);
	out.push_back((value >> 8) & 0xFF);
	out.push_back(value & 0xFF);
}

// Joue Parse() derrière une page de garde, dans un processus fils. Le test
// échoue si le fils meurt — donc si le parseur a lu hors du datagramme.
#define EXPECT_PARSE_NE_DEBORDE_PAS(paquet)                                       \
	do {                                                                      \
		GuardedBuffer guarded((paquet).data(), (paquet).size());           \
		ASSERT_TRUE(guarded.IsValid());                                    \
		EXPECT_EXIT({                                                      \
			RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(      \
				guarded.data(), (DWORD)guarded.Size());            \
			delete rtcp;                                               \
			_exit(0);                                                  \
		}, ::testing::ExitedWithCode(0), "");                              \
	} while (0)

// Un ReceiverReport minimal et VALIDE, pour préfixer un compound dont on veut
// éprouver le second sous-paquet (IsRTCP ne regarde que le premier).
void PushValidReceiverReport(std::vector<BYTE>& out)
{
	PushHeader(out, 0, 201, 1);
	Push32(out, 0x11223344);
}

} // namespace

// ---------------------------------------------------------------------------
// Les paquets qui mentent sur leur longueur. Chaque ligne annonce plus qu'elle
// ne porte, d'une façon différente ; le parseur ne doit lire aucun octet
// au-delà du datagramme.
// ---------------------------------------------------------------------------

struct LyingPacket
{
	const char* name;
	std::vector<BYTE> bytes;
	bool dump;	// REMB n'est décodé que par Dump()
};

TEST(RtcpHardening, AucunPaquetMenteurNeFaitLireHorsDuDatagramme)
{
	const LyingPacket cases[] = {
		{ "SR : annonce 8 octets, en fait lire 28 (ssrc, NTP, RTP ts, compteurs)", [] {
			std::vector<BYTE> p;
			PushHeader(p, 0, 200, 1);
			Push32(p, 0xDEADBEEF);
			return p; }(), false },
		{ "SR : 31 blocs de rapport annoncés, aucun porté", [] {
			std::vector<BYTE> p;
			PushHeader(p, 31, 200, 6);	//28 octets cohérents...
			Push32(p, 0x11111111);
			for (int i = 0; i < 5; ++i)	//...mais aucun bloc derrière
				Push32(p, 0);
			return p; }(), false },
		{ "RR de 4 octets, sans même son SSRC", [] {
			std::vector<BYTE> p;
			PushHeader(p, 0, 201, 0);
			return p; }(), false },
		{ "BYE : 31 SSRC annoncés, aucun porté", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 31, 203, 0);
			return p; }(), false },
		{ "BYE : une raison de 255 octets qui en porte un", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 1, 203, 2);
			Push32(p, 0x22222222);
			p.insert(p.end(), { 255, 'x', 0, 0 });
			return p; }(), false },
		{ "IJ : 31 gigues annoncées, aucune portée", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 31, 195, 0);
			return p; }(), false },
		// APP calcule la taille de ses données par `packetSize - 12` : sur 4
		// octets, la soustraction non signée donne ~4 Go, taille du malloc puis
		// du memcpy.
		{ "APP de 4 octets", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 0, 204, 0);
			return p; }(), false },
		{ "RTPFB de 4 octets, sans ses deux SSRC", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 1, 205, 0);
			return p; }(), false },
		{ "PSFB de 4 octets, sans ses deux SSRC", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 1, 206, 0);
			return p; }(), false },
		{ "SLI : le pictureId cherché dans un cinquième octet", [] {
			std::vector<BYTE> p;
			PushHeader(p, RTCPPayloadFeedback::SliceLossIndication, 206, 3);
			Push32(p, 0x66666666);
			Push32(p, 0x77777777);
			Push32(p, 0x89ABCDEF);	//le champ SLI, seul et dernier
			return p; }(), false },
		{ "REMB : 255 SSRC annoncés, aucun porté", [] {
			std::vector<BYTE> p;
			PushHeader(p, RTCPPayloadFeedback::ApplicationLayerFeeedbackMessage, 206, 4);
			Push32(p, 0x88888888);
			Push32(p, 0x99999999);
			p.insert(p.end(), { 'R', 'E', 'M', 'B', 255, 0x00, 0x01, 0x00 });
			return p; }(), true },
		// FIR et NACK (192, 193) ne sont jamais premiers, mais atteignables en second.
		{ "FIR de 4 octets", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 0, 192, 0);
			return p; }(), false },
		{ "NACK de 4 octets", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 0, 193, 0);
			return p; }(), false },
		{ "SDES : un CNAME de 200 octets qui en porte deux", [] {
			std::vector<BYTE> p;
			PushValidReceiverReport(p);
			PushHeader(p, 1, 202, 2);
			Push32(p, 0xABCDEF01);
			p.insert(p.end(), { 1, 200, 'a', 'b' });
			return p; }(), false },
	};

	for (const LyingPacket& c : cases)
	{
		SCOPED_TRACE(c.name);
		GuardedBuffer guarded(c.bytes.data(), c.bytes.size());
		ASSERT_TRUE(guarded.IsValid());
		EXPECT_EXIT({
			RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(guarded.data(), (DWORD)guarded.Size());
			if (rtcp && c.dump)
				rtcp->Dump();
			delete rtcp;
			_exit(0);
		}, ::testing::ExitedWithCode(0), "");
	}
}

// ---------------------------------------------------------------------------
// Le paquet composé lui-même
// ---------------------------------------------------------------------------

// Un compound bien formé reste parsé : le durcissement ne doit pas jeter le
// trafic honnête (garde-fou anti-régression).
TEST(RtcpCompound, UnPaquetValideResteParse)
{
	std::vector<BYTE> pkt;
	PushValidReceiverReport(pkt);

	RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(pkt.data(), pkt.size());
	ASSERT_TRUE(rtcp != NULL);
	EXPECT_EQ(1u, rtcp->GetPacketCount());
	EXPECT_EQ(RTCPPacket::ReceiverReport, rtcp->GetPacket(0)->GetType());
	delete rtcp;
}

// IsRTCP ne valide QUE le premier en-tête. Si un sous-paquet suivant n'a pas
// même la place d'un en-tête (4 octets), il ne faut pas le lire quand même.
TEST(RtcpCompound, UnSecondSousPaquetTronqueNEstPasLu)
{
	std::vector<BYTE> pkt;
	PushValidReceiverReport(pkt);
	//Trois octets : moins qu'un en-tête commun.
	pkt.push_back(0x81);
	pkt.push_back(200);
	pkt.push_back(0x00);

	EXPECT_PARSE_NE_DEBORDE_PAS(pkt);

	//Et le parseur rend ce qu'il a pu lire honnêtement, sans inventer.
	RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(pkt.data(), pkt.size());
	if (rtcp)
	{
		EXPECT_EQ(1u, rtcp->GetPacketCount());
		delete rtcp;
	}
}

// ---------------------------------------------------------------------------
// APP
// ---------------------------------------------------------------------------

TEST(RtcpApp, UnPaquetValideRendSesDonnees)
{
	std::vector<BYTE> pkt;
	PushHeader(pkt, 3, 204, 3); //16 octets
	Push32(pkt, 0x33333333);    //ssrc
	pkt.push_back('T');         //nom
	pkt.push_back('E');
	pkt.push_back('S');
	pkt.push_back('T');
	Push32(pkt, 0x0A0B0C0D);    //4 octets de données applicatives

	RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(pkt.data(), pkt.size());
	ASSERT_TRUE(rtcp != NULL);
	ASSERT_EQ(1u, rtcp->GetPacketCount());
	RTCPApp* app = (RTCPApp*)rtcp->GetPacket(0);
	EXPECT_EQ(0x33333333u, app->GetSSRC());
	EXPECT_EQ(4u, app->GetDataSize());
	delete rtcp;
}

// ---------------------------------------------------------------------------
// Feedback (RTPFB / PSFB)
// ---------------------------------------------------------------------------

// PLI reste le feedback le plus courant : il doit continuer de passer.
TEST(RtcpPayloadFeedback, UnePliValideResteParsee)
{
	std::vector<BYTE> pkt;
	PushHeader(pkt, RTCPPayloadFeedback::PictureLossIndication, 206, 2);
	Push32(pkt, 0x44444444);
	Push32(pkt, 0x55555555);

	RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(pkt.data(), pkt.size());
	ASSERT_TRUE(rtcp != NULL);
	ASSERT_EQ(1u, rtcp->GetPacketCount());
	RTCPPayloadFeedback* fb = (RTCPPayloadFeedback*)rtcp->GetPacket(0);
	EXPECT_EQ(RTCPPayloadFeedback::PictureLossIndication, fb->GetFeedbackType());
	EXPECT_EQ(0x44444444u, fb->GetSenderSSRC());
	EXPECT_EQ(0x55555555u, fb->GetMediaSSRC());
	delete rtcp;
}

// ---------------------------------------------------------------------------
// NACK
// ---------------------------------------------------------------------------

// L'aller-retour prouve que les champs sont aux bons décalages : NACK plaçait
// son BLP à l'offset 2 en lecture et à l'offset 6 en écriture.
TEST(RtcpNack, LesChampsSeRelisentLaOuIlsSontEcrits)
{
	RTCPNACK nack;
	nack.SetSSRC(0x0A0B0C0D);
	nack.SetFSN(0x1234);
	nack.SetBLP(0x5678);

	BYTE buffer[64];
	memset(buffer, 0, sizeof(buffer));
	DWORD len = nack.Serialize(buffer, sizeof(buffer));
	ASSERT_GT(len, 0u);

	RTCPNACK relu;
	ASSERT_GT(relu.Parse(buffer, len), 0u);
	EXPECT_EQ(0x0A0B0C0Du, relu.GetSSRC());
	EXPECT_EQ(0x1234, relu.GetFSN());
	EXPECT_EQ(0x5678, relu.GetBLP());
}

// ---------------------------------------------------------------------------
// SDES
// ---------------------------------------------------------------------------

TEST(RtcpSdes, UnCnameValideEstLu)
{
	std::vector<BYTE> pkt;
	PushHeader(pkt, 1, 202, 3); //16 octets
	Push32(pkt, 0xABCDEF01);
	pkt.push_back(1);           //CNAME
	pkt.push_back(4);
	pkt.push_back('i'); pkt.push_back('v'); pkt.push_back('e'); pkt.push_back('s');
	pkt.push_back(0);           //fin de liste
	pkt.push_back(0);           //padding jusqu'au mot de 32 bits

	RTCPCompoundPacket* rtcp = RTCPCompoundPacket::Parse(pkt.data(), pkt.size());
	ASSERT_TRUE(rtcp != NULL);
	ASSERT_EQ(1u, rtcp->GetPacketCount());
	RTCPSDES* sdes = (RTCPSDES*)rtcp->GetPacket(0);
	ASSERT_EQ(1u, sdes->GetDescriptionCount());
	RTCPSDES::Description* desc = sdes->GetDescription(0);
	ASSERT_EQ(1u, desc->GetItemCount());
	EXPECT_EQ(0xABCDEF01u, desc->GetSSRC());
	EXPECT_EQ(4, desc->GetItem(0)->GetSize());
	delete rtcp;
}

// ---------------------------------------------------------------------------
// IsRTCP et la garde de niveau compound
// ---------------------------------------------------------------------------

TEST(RtcpAdversarial, IsRtcpRejectsTooShort)
{
	BYTE b[3] = {0x80, 200, 0};  // < sizeof(rtcp_common_t) (4 octets)
	EXPECT_FALSE(RTCPCompoundPacket::IsRTCP(b, sizeof(b)));
}

TEST(RtcpAdversarial, IsRtcpRejectsWrongVersion)
{
	BYTE b[8] = {0};
	b[0] = 0x40; b[1] = 200;     // V=1, pt=SR
	EXPECT_FALSE(RTCPCompoundPacket::IsRTCP(b, sizeof(b)));
}

TEST(RtcpAdversarial, IsRtcpRejectsPtOutOfRange)
{
	BYTE b[8] = {0};
	b[0] = 0x80;
	b[1] = 100;  EXPECT_FALSE(RTCPCompoundPacket::IsRTCP(b, sizeof(b))); // < 200
	b[1] = 207;  EXPECT_FALSE(RTCPCompoundPacket::IsRTCP(b, sizeof(b))); // > 206
}

TEST(RtcpAdversarial, ParseNonRtcpReturnsNull)
{
	BYTE b[8] = {0};
	b[0] = 0x80; b[1] = 96;      // ressemble à du RTP, pas du RTCP
	EXPECT_EQ(RTCPCompoundPacket::Parse(b, sizeof(b)), nullptr);
}

// En-tête RTCP valide (V=2, pt=SR) mais champ length démesuré : Parse doit
// renvoyer NULL ("Wrong rtcp packet size") sans lire au-delà du buffer.
TEST(RtcpAdversarial, ParseRejectsLengthOverflow)
{
	BYTE b[8] = {0};
	b[0] = 0x80; b[1] = 200;     // V=2, SenderReport
	b[2] = 0xFF; b[3] = 0xFF;    // length = 0xFFFF mots -> ~256 Ko annoncés
	ASSERT_TRUE(RTCPCompoundPacket::IsRTCP(b, sizeof(b)));
	RTCPCompoundPacket* c = RTCPCompoundPacket::Parse(b, sizeof(b));
	EXPECT_EQ(c, nullptr) << "longueur RTCP débordante non rejetée";
	delete c; // no-op si nullptr
}
