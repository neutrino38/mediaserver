/**
 * test_remb_throttler.cpp — l'amortisseur du feedback sortant (RembThrottler)
 * et le paquet REMB.
 *
 * Une table de décision couvre la matrice des entrées (dialecte, variation,
 * temps, congestion, débit du pair, plafond externe) ; trois scénarios gardent
 * ce qu'une case isolée ne montre pas. Le pourquoi de chaque règle est dans
 * rembthrottler.h ; mécanismes : docs/RATE-CONTROL.md.
 *
 *     make check-ratecontrol
 */
#include <gtest/gtest.h>
#include <list>
#include <vector>

#include "rtp.h"
#include "rembthrottler.h"

namespace {

// ─────────────────────────────────────────────────────────────────────────────
// LOT 2 — l'amortisseur du feedback sortant (RembThrottler) et le paquet REMB.
//
// L'amortisseur est une fonction de décision pure : horloge donnée par
// l'appelant, aucune émission. Ses entrées forment une matrice (dialecte ×
// source × variation × temps × congestion × débit du pair × plafond externe) ;
// chaque ligne de la table ci-dessous en est une case. Le pourquoi de chaque
// règle, avec ses mesures datées, est dans rembthrottler.h.
// ─────────────────────────────────────────────────────────────────────────────

// Un appel à l'amortisseur : mesure locale, plafond externe, ou débit du pair.
struct ThrottlerStep
{
	enum Kind { Estimate, Cap, Peer } kind;
	DWORD bitrate;
	QWORD now;
	bool congestion;
};

ThrottlerStep Estimate(DWORD bitrate, QWORD now, bool congestion = true)
{
	return { ThrottlerStep::Estimate, bitrate, now, congestion };
}
ThrottlerStep Cap(DWORD bitrate, QWORD now)	{ return { ThrottlerStep::Cap, bitrate, now, true }; }
ThrottlerStep Peer(DWORD bitrate)		{ return { ThrottlerStep::Peer, bitrate, 0, true }; }

bool Apply(RembThrottler& throttler, const ThrottlerStep& step, DWORD& out)
{
	switch (step.kind)
	{
		case ThrottlerStep::Estimate:
			return throttler.OnEstimateChanged(step.bitrate, step.now, out, step.congestion);
		case ThrottlerStep::Cap:
			return throttler.SetMaxBitrate(step.bitrate, step.now, out);
		case ThrottlerStep::Peer:
			throttler.SetPeerBitrate(step.bitrate);
			return false;
	}
	return false;
}

const RembThrottler::Policy REMB  = RembThrottler::RembPolicy;
const RembThrottler::Policy TMMBR = RembThrottler::TmmbrPolicy;
const DWORD Silent = 0;	// « n'émet pas »

struct ThrottlerCase
{
	const char* cell;
	RembThrottler::Policy policy;
	std::vector<ThrottlerStep> given;	// résultats ignorés
	ThrottlerStep when;
	DWORD announced;			// Silent, ou la valeur émise
};

const ThrottlerCase kThrottlerCases[] = {
	// ── REMB : une baisse franche (> 3 %) part, le reste attend 200 ms ────────
	{ "REMB, première annonce",                          REMB,  {}, Estimate(500000, 0), 500000 },
	{ "REMB, hausse dans la période",                     REMB,  { Estimate(500000, 1000) }, Estimate(600000, 1100), Silent },
	{ "REMB, hausse après la période",                    REMB,  { Estimate(500000, 1000) }, Estimate(600000, 1201), 600000 },
	{ "REMB, baisse franche (-40 %) dans la période",     REMB,  { Estimate(500000, 1000) }, Estimate(300000, 1010), 300000 },
	{ "REMB, baisse franche (-5 %) dans la période",      REMB,  { Estimate(1000000, 1000) }, Estimate(950000, 1010), 950000 },
	{ "REMB, baisse dans le bruit (-1 %)",                REMB,  { Estimate(1000000, 1000) }, Estimate(990000, 1100), Silent },
	{ "REMB, baisse dans le bruit après la période",      REMB,  { Estimate(1000000, 1000) }, Estimate(960000, 1211), 960000 },
	{ "REMB, baisse sans congestion dans la période",     REMB,  { Estimate(2000000, 1000) }, Estimate(1000000, 1050, false), Silent },
	{ "REMB, baisse sans congestion après la période",    REMB,  { Estimate(2000000, 1000) }, Estimate(1000000, 1250, false), 1000000 },
	// ── REMB, plafond externe : composé par min() ─────────────────────────────
	{ "REMB, plafond qui mord",                           REMB,  { Estimate(2000000, 1000) }, Cap(800000, 1010), 800000 },
	{ "REMB, mesure au-dessus du plafond",                REMB,  { Estimate(2000000, 1000), Cap(800000, 1010) }, Estimate(2000000, 1300), 800000 },
	{ "REMB, plafond qui ne mord pas, dans la période",   REMB,  { Estimate(500000, 1000) }, Cap(900000, 1050), Silent },
	{ "REMB, plafond qui ne mord pas, après la période",  REMB,  { Estimate(500000, 1000) }, Cap(900000, 1300), 500000 },
	{ "REMB, plafond avant toute annonce",                REMB,  {}, Cap(800000, 1000), 800000 },
	{ "REMB, levée du plafond",                           REMB,  { Estimate(2000000, 1000), Cap(800000, 1010) }, Cap(RembThrottler::NoLimit, 1300), 2000000 },
	// ── TMMBR : pas de période ; hausse franche à 20 %, baisse franche à 10 % ─
	{ "TMMBR, bruit +4,4 % une minute plus tard",         TMMBR, { Estimate(4500000, 1000) }, Estimate(4700000, 61000), Silent },
	{ "TMMBR, bruit -4,7 % une minute plus tard",         TMMBR, { Estimate(4500000, 1000) }, Estimate(4290000, 61000), Silent },
	{ "TMMBR, hausse de 19 % dix secondes plus tard",     TMMBR, { Estimate(1000000, 1000) }, Estimate(1190000, 12000), Silent },
	{ "TMMBR, hausse franche (+20 %)",                    TMMBR, { Estimate(1000000, 1000) }, Estimate(1200000, 12100), 1200000 },
	{ "TMMBR, baisse dans le bruit (-5 %)",               TMMBR, { Estimate(1000000, 1000) }, Estimate(950000, 9000), Silent },
	{ "TMMBR, baisse franche (-10 %)",                    TMMBR, { Estimate(1000000, 1000) }, Estimate(900000, 9100), 900000 },
	{ "TMMBR, baisse d'un pas d'AIMD (-15 %)",            TMMBR, { Estimate(1000000, 1000) }, Estimate(850000, 1200), 850000 },
	{ "TMMBR, baisse sans congestion",                    TMMBR, { Estimate(2291280, 1000) }, Estimate(211060, 2026, false), Silent },
	{ "TMMBR, baisse de congestion",                      TMMBR, { Estimate(2291280, 1000) }, Estimate(1500000, 2026), 1500000 },
	// ── TMMBR, débit du pair : une hausse qu'il dépasse déjà n'apprend rien ───
	{ "TMMBR, hausse franche, pair inconnu",              TMMBR, { Estimate(2213936, 1000) }, Estimate(2784745, 6000), 2784745 },
	{ "TMMBR, hausse franche, pair au-delà",              TMMBR, { Estimate(2213936, 1000), Peer(2462000) }, Estimate(2784745, 6000), Silent },
	{ "TMMBR, hausse de 53 %, pair au-delà",              TMMBR, { Estimate(2213936, 1000), Peer(2462000) }, Estimate(3384364, 12000), Silent },
	{ "TMMBR, hausse franche, pair qui respecte",         TMMBR, { Estimate(500000, 1000), Peer(500000) }, Estimate(1000000, 6000), 1000000 },
	{ "TMMBR, hausse franche, pair à 105 % de l'annonce", TMMBR, { Estimate(500000, 1000), Peer(525000) }, Estimate(1000000, 6000), 1000000 },
	{ "TMMBR, hausse franche, pair à 106 % de l'annonce", TMMBR, { Estimate(500000, 1000), Peer(530000) }, Estimate(1000000, 6000), Silent },
	{ "TMMBR, baisse franche, pair au-delà",              TMMBR, { Estimate(2213936, 1000), Peer(2462000) }, Estimate(800000, 6000), 800000 },
	// ── TMMBR, plafond externe : comparé à ce qui a été ANNONCÉ ───────────────
	{ "TMMBR, plafond avant toute annonce",               TMMBR, {}, Cap(800000, 1000), 800000 },
	{ "TMMBR, plafond +5 % une minute plus tard",         TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010) }, Cap(525000, 60000), Silent },
	{ "TMMBR, plafond relevé de 40 %",                    TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010) }, Cap(700000, 61000), 700000 },
	{ "TMMBR, plafond baissé de 15 %",                    TMMBR, { Estimate(2000000, 1000), Cap(700000, 1010) }, Cap(595000, 1100), 595000 },
	{ "TMMBR, plafond relevé, pair au-delà de l'annonce", TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010), Peer(800000) }, Cap(700000, 5000), Silent },
	{ "TMMBR, plafond relevé, pair qui respecte",         TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010), Peer(500000) }, Cap(700000, 5000), 700000 },
	{ "TMMBR, hausse locale franche sous un plafond qui borne", TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010) }, Estimate(2600000, 5000), Silent },
	{ "TMMBR, levée du plafond",                          TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010) }, Cap(RembThrottler::NoLimit, 5000), 2000000 },
	{ "TMMBR, levée : la mesure retenue sous le plafond", TMMBR, { Estimate(2000000, 1000), Cap(500000, 1010), Estimate(2600000, 5000) }, Cap(RembThrottler::NoLimit, 6000), 2600000 },
};

TEST(RateControlThrottler, ChaqueCaseDeLaMatriceDecide)
{
	for (const ThrottlerCase& c : kThrottlerCases)
	{
		SCOPED_TRACE(c.cell);
		RembThrottler throttler;
		throttler.SetPolicy(c.policy);
		DWORD out = 0;
		for (const ThrottlerStep& step : c.given)
			Apply(throttler, step, out);

		out = 0;
		const bool sent = Apply(throttler, c.when, out);
		EXPECT_EQ(c.announced != Silent, sent);
		if (sent)
			EXPECT_EQ(c.announced, out);
	}
}

// Le plafond ne s'oublie pas quand la mesure locale passe en dessous puis
// remonte : la levée doit être explicite.
TEST(RateControlThrottler, LePlafondSurvitAUneMesureBasse)
{
	RembThrottler throttler;
	DWORD out = 0;

	ASSERT_TRUE(throttler.OnEstimateChanged(2000000, 1000, out));
	ASSERT_TRUE(throttler.SetMaxBitrate(800000, 1010, out));

	// Mesure locale sous le plafond : c'est elle qui gouverne.
	ASSERT_TRUE(throttler.OnEstimateChanged(400000, 1050, out));
	EXPECT_EQ(400000u, out);

	// Elle remonte : le plafond reprend la main.
	ASSERT_TRUE(throttler.OnEstimateChanged(2000000, 1400, out));
	EXPECT_EQ(800000u, out);

	// Levée explicite du plafond.
	ASSERT_TRUE(throttler.SetMaxBitrate(RembThrottler::NoLimit, 1700, out));
	EXPECT_EQ(2000000u, out);
}

// LE test de régression du relais. Le plafond se comparait à la MESURE locale :
// un plafond bien plus bas qu'elle passait pour une baisse franche à chaque fois
// qu'il arrivait, période ou pas. Séance netem du 2026-09-02 : le puits
// réémettait son TMMBR 9 fois par seconde, toujours la même valeur, et chacun
// repartait en relais vers la source — 2099 en 232 s, et 6 bascules de
// définition chez elle. La répétition périodique du plafond reste assurée par
// SendSenderReport, qui recompose sans rouvrir la décision.
TEST(RateControlThrottler, UnPlafondIdentiqueNeRepartPasEnTMMBR)
{
	RembThrottler throttler;
	throttler.SetPolicy(RembThrottler::TmmbrPolicy);
	DWORD out = 0;

	ASSERT_TRUE(throttler.OnEstimateChanged(2000000, 1000, out));
	ASSERT_TRUE(throttler.SetMaxBitrate(108712, 1010, out));
	ASSERT_EQ(108712u, out);

	// 232 s du régime mesuré : 9 plafonds identiques par seconde.
	int sent = 0;
	for (QWORD now = 1120; now < 1010 + 232000; now += 111)
		if (throttler.SetMaxBitrate(108712, now, out))
			sent++;

	EXPECT_EQ(0, sent) << "une valeur deja annoncee n'apprend rien au pair";
	EXPECT_EQ(108712u, throttler.GetLastAnnounced());
}

// Après un suivi non annoncé, la référence reste la dernière valeur ÉMISE : la
// remontée du pair se juge contre elle, et part dès qu'elle la dépasse d'un pas.
TEST(RateControlThrottler, ApresUnSuiviLaRemonteeSeJugeContreLaDerniereAnnonce)
{
	RembThrottler throttler;
	throttler.SetPolicy(RembThrottler::TmmbrPolicy);
	DWORD out = 0;

	ASSERT_TRUE(throttler.OnEstimateChanged(2291280, 1000, out));
	EXPECT_FALSE(throttler.OnEstimateChanged(211060, 2026, out, false));

	// Le pair a fini de s'échauffer, l'estimation remonte : 2,3 Mb/s n'est
	// qu'à +0,4 % de la dernière annonce, rien à dire ; 2,8 Mb/s est un pas.
	throttler.SetPeerBitrate(2000000);
	EXPECT_FALSE(throttler.OnEstimateChanged(2300000, 9000, out, false));
	EXPECT_TRUE(throttler.OnEstimateChanged(2800000, 10000, out, false));
	EXPECT_EQ(2800000u, out);
}

// Le champ REMB annonce le NOMBRE de SSRC qu'il porte : la valeur était écrite
// en dur à 1 alors que la liste en sérialise autant qu'elle en contient — un
// REMB à deux flux se lisait amputé du second.
TEST(RateControlRemb, LeChampAnnonceTousSesSSRC)
{
	std::list<DWORD> ssrcs;
	ssrcs.push_back(0x11111111);
	ssrcs.push_back(0x22222222);

	RTCPPayloadFeedback::ApplicationLayerFeeedbackField* field =
		RTCPPayloadFeedback::ApplicationLayerFeeedbackField::CreateReceiverEstimatedMaxBitrate(ssrcs, 500000);

	BYTE* payload = field->GetPayload();
	ASSERT_EQ(8u + 4 * 2, field->GetLength());
	EXPECT_EQ('R', payload[0]);
	EXPECT_EQ('E', payload[1]);
	EXPECT_EQ('M', payload[2]);
	EXPECT_EQ('B', payload[3]);
	EXPECT_EQ(2, payload[4]) << "Num SSRC ne compte pas les SSRC réellement portés";
	EXPECT_EQ(0x11111111u, get4(payload, 8));
	EXPECT_EQ(0x22222222u, get4(payload, 12));

	delete field;
}

// L'exposant/mantisse du REMB : le débit relu doit retomber sur celui qu'on a
// demandé, à la précision des 18 bits de mantisse près (0,4 % au pire).
TEST(RateControlRemb, LeDebitSeRelitAvecSaPrecision)
{
	const DWORD rates[] = { 16000, 300000, 2500000, 30000000, 0xFFFFFFFF };

	for (DWORD rate : rates)
	{
		std::list<DWORD> ssrcs;
		ssrcs.push_back(0x33333333);

		RTCPPayloadFeedback::ApplicationLayerFeeedbackField* field =
			RTCPPayloadFeedback::ApplicationLayerFeeedbackField::CreateReceiverEstimatedMaxBitrate(ssrcs, rate);

		BYTE* payload  = field->GetPayload();
		BYTE  exp      = payload[5] >> 2;
		QWORD mantissa = ((QWORD)(payload[5] & 0x03) << 16) | ((QWORD)payload[6] << 8) | payload[7];
		QWORD decoded  = mantissa << exp;

		// La troncature de la mantisse ne peut que sous-estimer, jamais gonfler
		// le débit annoncé — annoncer plus que mesuré dirait « fonce » à un pair
		// qui sature.
		EXPECT_LE(decoded, (QWORD)rate) << "débit " << rate;
		EXPECT_GE(decoded * 1000, (QWORD)rate * 995) << "débit " << rate;

		delete field;
	}
}

} // namespace
