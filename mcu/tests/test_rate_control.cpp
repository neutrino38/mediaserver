/**
 * test_rate_control.cpp — caractérisation du contrôle de débit (lot 0).
 *
 * Harnais du contrôle de débit (mécanismes : docs/RATE-CONTROL.md).
 * Les classes sous test — RemoteRateEstimator et
 * RemoteRateControl — sont pures : on les nourrit de paquets synthétiques à
 * horloge SIMULÉE via l'overload Update(ssrc, now, ts, size, mark), et on
 * observe l'estimation par un Listener de capture.
 *
 * CONVENTION (la même que le tag :ipv6) : chaque test affirme le comportement
 * CORRECT. Ceux qui échouent sur le code actuel — ils caractérisent les défauts
 * §3.1/§3.2/§3.3/§3.4 du diagnostic — portent le préfixe DISABLED_ et sont donc
 * exclus de `make check` ; le tableau de bord du chantier est :
 *
 *     make check-ratecontrol
 *
 * Le lot 1 corrige les défauts et LÈVE les préfixes DISABLED_ un à un : chaque
 * test levé devient un garde-fou. Les tests SANS préfixe passent avant comme
 * après — ce sont les garde-fous anti-régression du comportement déjà correct.
 *
 * HISTORIQUE. Classement initial (lot 0, 2026-08-15) : 7 DISABLED_ (rouges),
 * 4 gardes-fous verts ; deux mesures du classement ont corrigé le diagnostic
 * (dérive linéaire invisible §3.4 e ; throttle qui se réarme §3.1 bis).
 * LOT 1 (2026-08-15) : les 7 défauts corrigés (alignement sur le témoin
 * ../webrtc), tous les préfixes DISABLED_ levés — la suite entière est jouée
 * par `make check` et fait garde-fou.
 *
 * SUITE RateControlThreshold (2026-08-18) : deux défauts de la GARDE du
 * détecteur, rapportés par la séance de mesure du lot 3 — la re-montée
 * n'aboutit pas parce que des OverUsing interrompent la montée. LOT 1bis : les
 * deux corrigés, préfixes DISABLED_ levés ; la suite entière fait garde-fou.
 * La correction a demandé un TROISIÈME point que les mesures ont révélé : la
 * bascule exige que le délai continue de croître (offset >= prevOffset).
 */
#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <list>
#include <thread>
#include <unistd.h>
#include <vector>

#include "rtp.h"
#include "remoterateestimator.h"
#include "remoteratecontrol.h"
#include "rembthrottler.h"

namespace {

// Cadence vidéo simulée : 30 images/s de 1250 octets = 300 kb/s.
const DWORD kFrameMs    = 33;
const DWORD kFrameBytes = 1250;
const DWORD kTargetBps  = kFrameBytes * 8 * 1000 / kFrameMs; // ~303 kb/s

// Capture du seul point de sortie de l'estimateur.
class BitrateCapture : public RemoteRateEstimator::Listener
{
public:
	void onTargetBitrateRequested(DWORD bitrate, bool) override { targets.push_back(bitrate); }
	std::vector<DWORD> targets;
};

// Nourrit l'estimateur (overload 5 args, horloge simulée) d'un flux régulier :
// une image par tick de kFrameMs, horloge média alignée sur l'horloge murale.
// La taille d'image fixe le débit (défaut ~303 kb/s). Rend l'instant atteint.
QWORD FeedRegular(RemoteRateEstimator& estimator, DWORD ssrc, QWORD from, DWORD durationMs,
		  DWORD frameBytes = kFrameBytes)
{
	QWORD now = from;
	for (QWORD end = from + durationMs; now < end; now += kFrameMs)
		estimator.Update(ssrc, now, /*ts=*/now, frameBytes, /*mark=*/true);
	return now;
}

// Fait basculer le détecteur d'un flux en OverUsing par le critère RTT
// (rtt > 1,5 × précédent) : le moyen le plus court d'armer le retour de perte.
void ForceOveruseViaRtt(RemoteRateEstimator& estimator, DWORD ssrc, QWORD now)
{
	estimator.UpdateRTT(ssrc, 50, now);   // mémorise 50 ms
	estimator.UpdateRTT(ssrc, 100, now);  // 100 > 1,5×50 → OverUsing
}

// ---------------------------------------------------------------------------
// Suite RateControlEstimator — la machine AIMD, au niveau RemoteRateEstimator.
// ---------------------------------------------------------------------------

// GARDE-FOU : pas de trafic, pas d'estimation — le contrat de GetEstimatedBitrate.
TEST(RateControlEstimator, LEstimateurRendZeroSansTrafic)
{
	RemoteRateEstimator estimator;
	EXPECT_EQ(0u, estimator.GetEstimatedBitrate());
}

// GARDE-FOU : nourri correctement (overload 5 args), l'estimateur suit un flux
// régulier. C'est la référence : le chemin de production doit faire pareil.
TEST(RateControlEstimator, LEstimationSuitUnFluxRegulier)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	// 75 s simulées : le premier tick AIMD n'arrive qu'après le retard initial
	// de 500 + 60 000 ms, puis un tick par seconde.
	FeedRegular(estimator, ssrc, /*from=*/100000, /*durationMs=*/75000);

	DWORD estimation = estimator.GetEstimatedBitrate();
	EXPECT_GE(estimation, kTargetBps / 2)     << "estimation " << estimation << " pour " << kTargetBps << " b/s entrants";
	EXPECT_LE(estimation, kTargetBps * 3)     << "estimation " << estimation << " pour " << kTargetBps << " b/s entrants";
}

// L'estimation doit exister TÔT. L'initialisation valait 500 ms + 60 s (un
// « TMMBR skipping delay »), et comme la réestimation périodique est gardée par
// lastChange + 1000 < now, aucune estimation n'arrivait avant 61,5 s de vidéo
// continue : tout appel plus court était inobservable — constaté en mesure le
// 2026-08-17, deux appels de 50 s sans une seule trace « BWE: estimation ».
// Contrat : une estimation sous les 10 s, et rien avant 2 s (les accumulateurs
// ont le temps de se remplir : on ne prononce pas un débit sur trois paquets).
TEST(RateControlEstimator, LEstimationArriveDansLesPremieresSecondes)
{
	RemoteRateEstimator estimator;
	BitrateCapture capture;
	const DWORD ssrc = 0x1234;
	const QWORD start = 100000;

	estimator.AddListener(&capture);

	FeedRegular(estimator, ssrc, start, /*durationMs=*/2000);
	EXPECT_TRUE(capture.targets.empty())
		<< "estimation prononcée après 2 s : les accumulateurs n'ont pas eu le temps de se remplir";

	FeedRegular(estimator, ssrc, start + 2000, /*durationMs=*/8000);
	ASSERT_FALSE(capture.targets.empty())
		<< "aucune estimation après 10 s de flux régulier — retard initial trop long";

	DWORD estimation = estimator.GetEstimatedBitrate();
	EXPECT_GE(estimation, kTargetBps / 2) << "estimation " << estimation;
	EXPECT_LE(estimation, kTargetBps * 3) << "estimation " << estimation;

	estimator.RemoveListener(&capture);
}

// §3.1 — le chemin de PRODUCTION : rtpsession.cpp:3792 passait getTimeMS()
// comme TAILLE (chaque paquet déclarait ~2,6 milliards d'octets, estimation
// écrêtée au maximum en permanence). Depuis le lot 1 la taille sort du paquet
// (GetSize()) et l'argument piège n'existe plus. Ce test reproduit l'appel de
// production et exige le même résultat que le flux régulier ci-dessus.
TEST(RateControlEstimator, LEstimationSuitLeCheminDeProduction)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	RTPTimedPacket packet(MediaFrame::Video, /*codec=*/96, /*type=*/96);
	packet.SetSSRC(ssrc);
	packet.SetClockRate(90000);
	static BYTE payload[kFrameBytes];
	memset(payload, 0x42, sizeof(payload));
	packet.SetPayload(payload, kFrameBytes);
	packet.SetMark(true);

	// Base d'horloge réaliste (ms d'époque, 2026) : c'est sa troncature DWORD,
	// ~2,6 milliards, que le défaut §3.1 transforme en taille de paquet.
	QWORD now = 1755000000000ULL;
	DWORD ts  = 0;
	for (QWORD end = now + 75000; now < end; now += kFrameMs)
	{
		packet.SetTime(now);
		packet.SetTimestamp(ts += kFrameMs * 90); // 90 kHz
		// Depuis le lot 1, la taille sort du paquet : le 3e argument — qui
		// recevait getTimeMS() en production — n'existe plus.
		estimator.Update(ssrc, &packet);
	}

	DWORD estimation = estimator.GetEstimatedBitrate();
	EXPECT_GE(estimation, kTargetBps / 2) << "estimation " << estimation;
	EXPECT_LE(estimation, kTargetBps * 3) << "estimation " << estimation
		<< " — écrêtée au max configuré : la taille recue est un horodatage (§3.1)";
}

// §3.1 bis — rtpsession.cpp:3823 passe une TAILLE comme instant à UpdateLost.
// GARDE-FOU, et une MESURE du lot 0 qui corrige le diagnostic : le throttle
// n'est PAS « définitivement désarmé » — il se réarme seul au tick suivant
// (lastChange = now). Les dégâts réels de l'échange d'arguments sont un tick
// supplémentaire immédiat, avgChangePeriod empoisonné (~100 ticks à décroître
// de 0,9^n) et la conversion double→DWORD hors plage de responseTime (UB).
// Ce test fige le contrat qui, lui, tient déjà : un instant incohérent ne
// démultiplie pas les notifications.
TEST(RateControlEstimator, UnRapportDePerteNeDesarmePasLeThrottle)
{
	RemoteRateEstimator estimator;
	BitrateCapture capture;
	estimator.AddListener(&capture);
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, 100000, 65000);
	ForceOveruseViaRtt(estimator, ssrc, now);

	// L'appel de production : le 3e argument est en réalité la taille du
	// paquet de perte (~1100), soit un « instant » très antérieur au présent.
	estimator.UpdateLost(ssrc, 3, 1100);

	// 2 s de flux régulier après le rapport : le throttle limite à ~1 tick/s.
	size_t before = capture.targets.size();
	FeedRegular(estimator, ssrc, now, 2000);
	size_t ticks = capture.targets.size() - before;

	EXPECT_LE(ticks, 6u) << ticks << " notifications en 2 s : le throttle "
		"une-par-seconde est désarmé (§3.1 bis)";
}

// Plancher 128 000 — SetTemporalMaxLimit rejette silencieusement tout maximum
// ≤ 128 kb/s (remoterateestimator.cpp:520), ce qui interdit d'annoncer un
// réseau lent. Contrat : une limite basse est acceptée et appliquée.
TEST(RateControlEstimator, UneLimiteTemporelleBasseEstRespectee)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, 100000, 65000);
	ASSERT_GT(estimator.GetEstimatedBitrate(), 64000u) << "prérequis : estimation établie";

	estimator.SetTemporalMaxLimit(64000);
	FeedRegular(estimator, ssrc, now, 3000); // au moins un tick applique la borne

	EXPECT_LE(estimator.GetEstimatedBitrate(), 64000u)
		<< "la limite 64 kb/s a été ignorée (plancher 128 000)";
}

// ─── Plafond FENÊTRÉ (mesure alice_bob_1 du 2026-08-22) ─────────────────────
// Lien sain à 87 Mb/s, zéro OverUsing, et pourtant l'annonce s'effondrait de
// 826 à 165 kb/s en une seconde : le plafond glissant (1,5 × entrant) suivait
// chaque trou d'émission de la source — réouverture d'encodeur du pair — et le
// pair, qui obéit à la lettre à l'annonce, en faisait son nouveau régime ; la
// re-montée à +8 %/s donnait l'oscillation de 20 s. Contrat : sans signal de
// congestion, un trou plus court que la fenêtre ne fait pas chuter l'annonce.
TEST(RateControlEstimator, UnTrouDEmissionDeLaSourceNeFaitPasChuterLAnnonce)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;
	const DWORD kHighFrameBytes = 8250; // ~2 Mb/s à 30 im/s
	const DWORD kLowFrameBytes  = 250;  // ~60 kb/s : le trou

	QWORD now = FeedRegular(estimator, ssrc, 100000, 65000, kHighFrameBytes);
	DWORD before = estimator.GetEstimatedBitrate();
	ASSERT_GT(before, 1000000u) << "prérequis : estimation établie sur le flux à 2 Mb/s";

	now = FeedRegular(estimator, ssrc, now, 2000, kLowFrameBytes);
	DWORD during = estimator.GetEstimatedBitrate();

	EXPECT_GE(during, before * 9 / 10)
		<< "un trou d'émission de 2 s a fait chuter l'annonce de " << before
		<< " à " << during << " sans aucun signal de congestion";
}

// GARDE-FOU : l'anti-spirale reste — une baisse DURABLE de la source finit par
// être suivie, la fenêtre du plafond une fois écoulée. Sans lui, on annoncerait
// indéfiniment 1,5 × un débit qui ne circule plus.
TEST(RateControlEstimator, UneBaisseDurableDeLaSourceEstSuivie)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, 100000, 65000, 8250);
	ASSERT_GT(estimator.GetEstimatedBitrate(), 1000000u) << "prérequis : estimation établie";

	// 15 s à ~60 kb/s : la fenêtre (5 s) est largement écoulée.
	FeedRegular(estimator, ssrc, now, 15000, 250);

	EXPECT_LE(estimator.GetEstimatedBitrate(), 200000u)
		<< "l'anti-spirale est perdu : l'annonce ne suit plus une baisse durable";
}

// RÉGRESSION (mcu-gris.log, 2026-08-26) : une renégociation (ajout/retrait de
// piste audio) a interrompu toute réception vidéo plus de 5 s (la fenêtre du
// plafond glissant) ; à la reprise, au même débit qu'avant la coupure, le
// plafond a annoncé le plancher (16 kb/s) au lieu de suivre la reprise —
// l'image est restée grise le temps d'une remontée AIMD de plusieurs dizaines
// de secondes. Une coupure TOTALE n'est pas un signal de congestion, à la
// différence d'une baisse durable mais non nulle (test ci-dessus).
TEST(RateControlEstimator, UneCoupureDePlusDe5sNeFaitPasChuterLAnnonce)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;
	const DWORD kHighFrameBytes = 8250; // ~2 Mb/s à 30 im/s

	QWORD now = FeedRegular(estimator, ssrc, 100000, 65000, kHighFrameBytes);
	DWORD before = estimator.GetEstimatedBitrate();
	ASSERT_GT(before, 1000000u) << "prérequis : estimation établie sur le flux à 2 Mb/s";

	// Coupure totale (aucun paquet), plus longue que la fenêtre de 5 s.
	now += 5200;

	// Reprise au même débit qu'avant la coupure.
	estimator.Update(ssrc, now, /*ts=*/now, kHighFrameBytes, /*mark=*/true);
	DWORD after = estimator.GetEstimatedBitrate();

	EXPECT_GE(after, before / 2)
		<< "une coupure de 5,2 s sans trafic a fait chuter l'annonce de " << before
		<< " à " << after << " au lieu de suivre la reprise";
}

// ---------------------------------------------------------------------------
// Suite RateControlDetector — le détecteur par flux, au niveau RemoteRateControl.
// ---------------------------------------------------------------------------

// §3.2 + §3.4 b — le facteur d'oubli est exponentié par une DIFFÉRENCE DE
// TAILLES signée (pow(1-alpha, deltaSize·30/1000)) : une image P après une
// grosse I rend varNoise négative, puis sqrt(varNoise) NaN, et le détecteur
// par délai meurt. Contrat : varNoise reste une variance — finie et positive.
TEST(RateControlDetector, LeBruitResteUneVariance)
{
	RemoteRateControl ctrl;
	QWORD time = 100000, ts = 100000;

	// Une image I de 100 Ko puis des P de 1 Ko : le scénario le plus banal du
	// monde vidéo, et le déclencheur du §3.2.
	ctrl.Update(time, ts, 100000, true);
	for (int i = 0; i < 60; ++i)
	{
		time += kFrameMs;
		ts   += kFrameMs;
		ctrl.Update(time, ts, 1000, true);
		double noise = ctrl.GetNoise();
		ASSERT_TRUE(std::isfinite(noise)) << "varNoise NaN/inf a l'image " << i;
		ASSERT_GE(noise, 0.0)             << "varNoise negative (" << noise << ") a l'image " << i;
	}
}

// §3.4 d — l'amont ne mesure le bruit qu'en état stable (Normal) : mesurer le
// bruit pendant une congestion revient à prendre la congestion pour du bruit
// (overuse_estimator.cc:62-68). La condition fut en commentaire de 2013 au
// lot 1. Contrat : varNoise est gelée en OverUsing.
TEST(RateControlDetector, LeBruitEstGeleEnSurutilisation)
{
	RemoteRateControl ctrl;
	QWORD time = 100000, ts = 100000;
	for (int i = 0; i < 400; ++i)
	{
		time += kFrameMs + 2;
		ts   += kFrameMs;
		ctrl.Update(time, ts, 1000, true);
	}
	ASSERT_EQ(RemoteRateControl::OverUsing, ctrl.GetUsage()) << "prérequis : congestion vue";

	// La congestion continue, avec des tailles d'image qui varient.
	double frozen = ctrl.GetNoise();
	for (int i = 0; i < 60; ++i)
	{
		time += kFrameMs + 2;
		ts   += kFrameMs;
		ctrl.Update(time, ts, (i % 2) ? 1100 : 900, true);
		ASSERT_EQ(RemoteRateControl::OverUsing, ctrl.GetUsage());
	}
	EXPECT_DOUBLE_EQ(frozen, ctrl.GetNoise())
		<< "varNoise mesurée pendant la surutilisation (§3.4 d)";
}

// §3.4 c — la mise à jour de la covariance s'écrase elle-même : E[1][0] et
// E[1][1] lisent E[0][0]/E[0][1] DÉJÀ réécrits (il manque les temporaires
// e00/e01 de l'amont). GARDE-FOU : l'invariant semi-défini positif — celui que
// l'amont vérifie par RTC_DCHECK (overuse_estimator.cc:90-93) — TIENT sur
// cette entrée malgré l'écrasement (mesure lot 0) ; le correctif (c) reste
// dicté par la comparaison au témoin, et ce test garde l'invariant pendant.
TEST(RateControlDetector, LaCovarianceResteSemiDefiniePositive)
{
	RemoteRateControl ctrl;
	QWORD time = 100000, ts = 100000;
	const DWORD sizes[] = { 600, 1400, 1000, 800 };
	const int   jitter[] = { 0, 4, -2, 1 };
	for (int i = 0; i < 500; ++i)
	{
		time += kFrameMs + jitter[i % 4];
		ts   += kFrameMs;
		ctrl.Update(time, ts, sizes[i % 4], true);
		ASSERT_TRUE(ctrl.CovarianceIsPositiveSemiDefinite())
			<< "covariance non semi-définie positive à l'image " << i << " (§3.4 c)";
	}
}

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

// Le vrai listener n'est pas passif : RTPSession::onTargetBitrateRequested
// envoie le REMB, et pour nommer les flux qu'il couvre il rappelle
// GetSSRCs(). Le harnais, lui, ne rappelait jamais l'estimateur — c'est
// exactement ce que ce test ajoute.
class ReentrantCapture : public RemoteRateEstimator::Listener
{
public:
	ReentrantCapture(RemoteRateEstimator& estimator) : estimator(estimator) {}

	void onTargetBitrateRequested(DWORD bitrate, bool) override
	{
		estimator.GetSSRCs(ssrcs);
		estimated = estimator.GetEstimatedBitrate();
		notifications++;
	}

	RemoteRateEstimator&	estimator;
	std::list<DWORD>	ssrcs;
	DWORD			estimated = 0;
	int			notifications = 0;
};

// GARDE-FOU : un listener a le droit d'interroger l'estimateur depuis la
// notification. La consigne était publiée SOUS le verrou écrivain, et Use n'est
// pas réentrant : le premier REMB pendait le thread RTP définitivement — la
// patte vidéo muette, puis toute destruction de session bloquée derrière
// (RTPSession::DeleteStreams attend un IncUse qui ne sera jamais rendu).
TEST(RateControlEstimator, UnListenerPeutInterrogerLEstimateurDepuisLaNotification)
{
	// Sur le tas et volontairement fui si le thread pend : un thread bloqué ne
	// se joint pas, et détruire l'estimateur sous ses pieds remplacerait le
	// diagnostic par un crash.
	RemoteRateEstimator* estimator = new RemoteRateEstimator();
	ReentrantCapture* listener = new ReentrantCapture(*estimator);

	estimator->AddListener(listener);
	estimator->AddStream(0x1234);

	std::atomic<bool> done(false);
	std::thread feeder([&] {
		FeedRegular(*estimator, 0x1234, 1000, 8000);
		done = true;
	});

	for (int i = 0; i < 500 && !done; i++)
		usleep(10000);

	if (!done)
	{
		feeder.detach();
		FAIL() << "notification sous verrou : le thread qui nourrit l'estimateur est pendu";
	}

	feeder.join();
	EXPECT_GT(listener->notifications, 0) << "aucune consigne publiée en 8 s de trafic";
	EXPECT_FALSE(listener->ssrcs.empty()) << "le listener n'a pas pu lire les SSRC couverts";

	estimator->RemoveListener(listener);
	delete listener;
	delete estimator;
}

// Listener lent : il tient la notification assez longtemps pour qu'un autre
// thread tente de le retirer PENDANT qu'il est appelé.
class SlowCapture : public RemoteRateEstimator::Listener
{
public:
	void onTargetBitrateRequested(DWORD bitrate, bool) override
	{
		notifying = true;
		usleep(300000);
		calls++;
		notifying = false;
	}

	std::atomic<bool>	notifying{false};
	std::atomic<int>	calls{0};
};

// GARDE-FOU : RemoveListener doit ATTENDRE la fin d'une notification en vol.
// Sinon ~RTPSession libère la session alors que le thread RTP d'une autre jambe
// du même Endpoint est en train de l'appeler — écriture après libération, tas
// corrompu, et crash différé ailleurs (ici, dans le SSL_free du DTLS).
TEST(RateControlEstimator, RemoveListenerAttendLaNotificationEnVol)
{
	RemoteRateEstimator estimator;
	SlowCapture listener;

	estimator.AddListener(&listener);
	estimator.AddStream(0x1234);

	std::atomic<bool> done(false);
	std::thread feeder([&] {
		FeedRegular(estimator, 0x1234, 1000, 8000);
		done = true;
	});

	// Attendre d'être effectivement DANS la notification.
	for (int i = 0; i < 1000 && !listener.notifying && !done; i++)
		usleep(1000);
	ASSERT_TRUE(listener.notifying) << "aucune notification observée : le test ne prouve rien";

	estimator.RemoveListener(&listener);
	// C'est l'assertion utile : au retour, plus rien ne tient le listener.
	EXPECT_FALSE(listener.notifying)
		<< "RemoveListener a rendu la main pendant une notification : "
		   "le listener peut être détruit sous les pieds de l'appelant";

	const int atRemoval = listener.calls;
	usleep(500000);
	EXPECT_EQ(atRemoval, listener.calls) << "notifié après RemoveListener";

	feeder.join();
}

// ---------------------------------------------------------------------------
// Suite RateControlDetector, scénarios — le détecteur par flux nourri par
// phases. Une ligne de la table est une suite de phases, chacune suivie de ce
// qu'elle doit laisser : l'hypothèse courante, ou le nombre d'ÉPISODES de
// surutilisation depuis le début. Un épisode dure quelques images et
// l'hypothèse revient à Normal juste après : c'est leur nombre, relevé après
// chaque image, qui dit si une congestion a été déclarée. Séance de mesure du
// 2026-08-18 (annexe D) : des OverUsing à mi-course interrompaient la montée et
// clouaient l'estimation à 1210 kb/s pour 1804 kb/s réellement reçus.
// ---------------------------------------------------------------------------

// Gigue deterministe. Pas de rand() : un test doit se rejouer a l'identique, et
// un defaut qui n'apparait qu'une fois sur trois ne se corrige pas. Le
// generateur est un LCG minimal, dont on ne veut que la reproductibilite.
class Jitter
{
public:
	explicit Jitter(DWORD seed) : state(seed) {}

	// Ecart signe, borne a +/- amplitudeMs.
	int Next(int amplitudeMs)
	{
		state = state * 1103515245u + 12345u;
		const int span = 2 * amplitudeMs + 1;
		return (int)((state >> 16) % span) - amplitudeMs;
	}

private:
	DWORD state;
};

struct DetectorPhase
{
	enum Kind
	{
		Steady,		// une image d'un paquet par cadence, retardée de extraMs
				// à chaque image : 0 régulier, 1 image = un à-coup, n
				// images = une file qui se remplit
		Jittered,	// arrivée gigue de ±amplitude, plus une dérive par image
		Gop,		// un GOP par seconde : l'image clé arrive 20 ms en retard,
				// la suivante rattrape
		Loss,		// 10 paquets par image, un rapport de perte par seconde
		Packets,	// 10 paquets par image, aucun rapport
	} kind;
	int count;		// images, ou secondes pour Loss
	int a = 0;		// extraMs, amplitudeMs, ou pertes par rapport
	int drift = 0;		// Jittered seulement
	enum Expect { None, OverUsing, NotOverUsing, NoEpisode, SomeEpisode } expect = None;
};

DetectorPhase Steady(int frames, int extraMs = 0)		{ return { DetectorPhase::Steady, frames, extraMs }; }
DetectorPhase Jittered(int frames, int amplitudeMs, int driftMs = 0)	{ return { DetectorPhase::Jittered, frames, amplitudeMs, driftMs }; }
DetectorPhase Gop(int frames)					{ return { DetectorPhase::Gop, frames }; }
DetectorPhase Loss(int seconds, int lostPerReport)		{ return { DetectorPhase::Loss, seconds, lostPerReport }; }
DetectorPhase Packets(int frames)				{ return { DetectorPhase::Packets, frames }; }
DetectorPhase Then(DetectorPhase phase, DetectorPhase::Expect expect)
{
	phase.expect = expect;
	return phase;
}

// Rejoue des phases sur un détecteur et compte ses entrées en OverUsing.
class DetectorScenario
{
public:
	DetectorScenario(RemoteRateControl& ctrl, DWORD seed) : ctrl(ctrl), jitter(seed) {}

	void Run(const DetectorPhase& phase)
	{
		switch (phase.kind)
		{
			case DetectorPhase::Steady:
				for (int i = 0; i < phase.count; ++i)
				{
					time += kFrameMs + phase.a;
					ts   += kFrameMs;
					Frame(1, 1000);
				}
				break;
			case DetectorPhase::Jittered:
			{
				// L'arrivée reste strictement croissante : un paquet qui doublerait
				// le précédent serait ignoré par la garde de désordonnancement.
				QWORD nominal = time;
				for (int i = 0; i < phase.count; ++i)
				{
					nominal += kFrameMs + phase.drift;
					const int ecart = jitter.Next(phase.a);
					time = (QWORD)std::max<int64_t>((int64_t)nominal + ecart, (int64_t)time + 1);
					ts  += kFrameMs;
					Frame(1, 1000);
				}
				break;
			}
			case DetectorPhase::Gop:
				for (int i = 0; i < phase.count; ++i)
				{
					const bool cle = (i % 30) == 0;
					const int retard = cle ? 20 : ((i % 30) == 1 ? -20 : 0);
					ts += kFrameMs;
					time = (QWORD)std::max<int64_t>((int64_t)time + kFrameMs + retard, (int64_t)time + 1);
					Frame(1, cle ? 20000 : 1000);
				}
				break;
			case DetectorPhase::Loss:
				// Un rapport par seconde, comme RTCP, y compris à zéro perte :
				// c'est lui qui ramène le chemin au calme.
				for (int s = 0; s < phase.count; ++s)
				{
					for (int i = 0; i < 30; ++i)
					{
						time += kFrameMs;
						ts   += kFrameMs;
						Frame(10, 100);
					}
					ctrl.UpdateLost(phase.a, time);
					Observe();
				}
				break;
			case DetectorPhase::Packets:
				for (int i = 0; i < phase.count; ++i)
				{
					time += kFrameMs;
					ts   += kFrameMs;
					Frame(10, 100);
				}
				break;
		}
	}

	bool Over() const	{ return ctrl.GetUsage() == RemoteRateControl::OverUsing; }

	int episodes = 0;

private:
	void Frame(int packets, DWORD size)
	{
		for (int p = 0; p < packets; ++p)
			ctrl.Update(time, ts, size, /*mark=*/p == packets - 1);
		Observe();
	}

	void Observe()
	{
		const bool over = Over();
		if (over && !wasOver)
			++episodes;
		wasOver = over;
	}

	RemoteRateControl& ctrl;
	Jitter jitter;
	QWORD time = 100000;
	QWORD ts   = 100000;
	bool wasOver = false;
};

const auto OVER  = DetectorPhase::OverUsing;
const auto CALM  = DetectorPhase::NotOverUsing;
const auto NONE  = DetectorPhase::NoEpisode;
const auto SOME  = DetectorPhase::SomeEpisode;

struct DetectorCase
{
	const char* name;
	RemoteRateControl::Region region;
	DWORD seed;				// pour les phases Jittered
	std::vector<DetectorPhase> phases;
};

const DetectorCase kDetectorCases[] = {
	// ── Délai : une file qui se remplit est une congestion, et le calme revient.
	// Le code de 2013 passait au filtre la dérivée SECONDE du délai, nulle pour
	// une dérive linéaire : il ne la voyait jamais.
	{ "une dérive de 2 ms par image est vue", RemoteRateControl::MaxUnknown, 0,
	  { Then(Steady(400, 2), OVER) } },
	{ "le calme revient quand la dérive cesse", RemoteRateControl::MaxUnknown, 0,
	  { Then(Steady(400, 2), OVER), Then(Steady(400), CALM) } },
	{ "une dérive reste vue en NearMax, où le seuil est le plus bas", RemoteRateControl::NearMax, 0,
	  { Then(Steady(400, 2), OVER) } },
	// ── La garde : une DURÉE de surutilisation continue, remise à zéro sous le
	// seuil. Les candidats survivaient au calme et s'additionnaient.
	{ "un à-coup isolé de 40 ms", RemoteRateControl::MaxUnknown, 0,
	  { Then(Steady(300), NONE), Steady(1, 40), Then(Steady(150), NONE) } },
	{ "trois à-coups de 32 ms que 2 s de calme séparent", RemoteRateControl::MaxUnknown, 0,
	  { Steady(300), Steady(1, 32), Then(Steady(60), NONE),
	    Steady(1, 32), Steady(60), Steady(1, 32), Then(Steady(60), NONE) } },
	// Le seuil tombe de 35 à 12 ms en NearMax : un à-coup de 20 ms, entre les
	// deux, isole l'effet de la région. Elle ne décide pas seule du verdict.
	{ "trois à-coups de 20 ms en BelowMax", RemoteRateControl::BelowMax, 0,
	  { Steady(300), Steady(1, 20), Steady(60), Steady(1, 20), Steady(60), Steady(1, 20), Then(Steady(60), NONE) } },
	{ "trois à-coups de 20 ms en NearMax", RemoteRateControl::NearMax, 0,
	  { Steady(300), Steady(1, 20), Steady(60), Steady(1, 20), Steady(60), Steady(1, 20), Then(Steady(60), NONE) } },
	// ── Gigue : elle ne remplit aucune file. Les deux lignes forment une paire,
	// même générateur et même amplitude, seule la dérive change : sans la
	// seconde, la première ne prouverait pas que le harnais mord.
	{ "une gigue de ±30 ms sans dérive", RemoteRateControl::MaxUnknown, 1,
	  { Then(Jittered(300, 2), NONE), Then(Jittered(600, 30), NONE) } },
	{ "une dérive de 2 ms noyée dans ±30 ms de gigue", RemoteRateControl::MaxUnknown, 3,
	  { Jittered(300, 2), Then(Jittered(600, 30, 2), SOME) } },
	{ "un GOP par seconde, l'image clé en retard de 20 ms", RemoteRateControl::MaxUnknown, 0,
	  { Then(Gop(900), NONE) } },
	// ── Pertes : seuil de 2,5 %, franchi dans les deux sens. Chaque chemin porte
	// son hypothèse : un délai sain n'efface pas une congestion de pertes. Les
	// cinq images sans rapport évitent de relever l'hypothèse à l'instant même
	// du dernier rapport.
	{ "20 % de pertes pendant 10 s", RemoteRateControl::MaxUnknown, 0,
	  { Loss(10, 60), Then(Packets(5), OVER) } },
	{ "1 %, puis 10 %, puis 1 % de pertes", RemoteRateControl::MaxUnknown, 0,
	  { Then(Loss(8, 3), CALM), Then(Loss(8, 30), OVER), Then(Loss(8, 3), CALM) } },
	{ "trois rafales de pertes que 10 s propres séparent", RemoteRateControl::MaxUnknown, 0,
	  { Loss(5, 0),
	    Loss(1, 60), Then(Loss(10, 0), CALM),
	    Loss(1, 60), Then(Loss(10, 0), CALM),
	    Loss(1, 60), Then(Loss(10, 0), CALM) } },
	// Séance du 2026-08-18, patte cx-31 : un seul rapport de perte, plus aucun
	// ensuite, et l'hypothèse restait OverUsing à vie ; l'estimation est
	// tombée au plancher de 16 kb/s pendant 201 s. Le délai porte l'horloge
	// qui la fait expirer.
	{ "une congestion de pertes que plus aucun rapport ne confirme", RemoteRateControl::MaxUnknown, 0,
	  { Then(Loss(8, 60), OVER), Then(Packets(300), CALM) } },
};

TEST(RateControlDetector, ChaqueScenarioRendSonVerdict)
{
	for (const DetectorCase& c : kDetectorCases)
	{
		SCOPED_TRACE(c.name);
		RemoteRateControl ctrl;
		ctrl.SetRateControlRegion(c.region);
		DetectorScenario scenario(ctrl, c.seed);
		for (size_t i = 0; i < c.phases.size(); ++i)
		{
			const DetectorPhase& phase = c.phases[i];
			scenario.Run(phase);
			switch (phase.expect)
			{
				case DetectorPhase::None:	break;
				case DetectorPhase::OverUsing:	EXPECT_TRUE(scenario.Over()) << "après la phase " << i; break;
				case DetectorPhase::NotOverUsing: EXPECT_FALSE(scenario.Over()) << "après la phase " << i; break;
				case DetectorPhase::NoEpisode:	EXPECT_EQ(0, scenario.episodes) << "après la phase " << i; break;
				case DetectorPhase::SomeEpisode: EXPECT_GT(scenario.episodes, 0) << "après la phase " << i; break;
			}
		}
	}
}

// Le même signal que la gigue sans dérive, au niveau de l'estimateur : ce que
// la gigue coûte vraiment n'est pas une bascule d'hypothèse, c'est le débit
// qu'on annonce au pair.
TEST(RateControlJitter, UneGigueNAffaissePasLEstimation)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;
	Jitter jitter(2);

	QWORD nominal = 100000, time = 100000, ts = 100000;
	for (int i = 0; i < 2400; ++i)	// ~80 s : le premier tick AIMD passe
	{
		nominal += kFrameMs;
		const int ecart = i < 300 ? jitter.Next(2) : jitter.Next(30);
		time = (QWORD)std::max<int64_t>((int64_t)nominal + ecart, (int64_t)time + 1);
		ts  += kFrameMs;
		estimator.Update(ssrc, time, ts, kFrameBytes, /*mark=*/true);
	}

	const DWORD estimation = estimator.GetEstimatedBitrate();
	EXPECT_GE(estimation, (DWORD)(kTargetBps * 0.75))
		<< "estimation " << estimation << " effondrée par la gigue, pour "
		<< kTargetBps << " b/s réellement reçus";
}

// ---------------------------------------------------------------------------
// Suite RateControlBrake — lot A de docs/reference/kalman-vs-webrtc.md : ce qui
// separe encore notre AIMD de celui du temoin, cote reaction.
// ---------------------------------------------------------------------------

// E1. UpdateLost et UpdateRTT rendent un NIVEAU, pas un front, et sont appeles a
// chaque trou de numero de sequence — pendant une congestion, le trou est la
// regle. Sans frein, chacun relançait toute la machine AIMD : mesure du
// 2026-08-18, 102 reestimations en 5,1 s, une toutes les 12 ms, et l'estimation
// qui degringole de 664 a 233 kb/s pendant que l'entrant tient 720.
// Contrat : le temoin ne descend qu'au front, ou apres clamp(rtt, 10, 200) ms
// (aimd_rate_control.cc, TimeToReduceFurther).
//
// Ce test forme une PAIRE avec LeFreinLaissePasserLaReactionSuivante : meme
// preparation, meme rapport de perte, seul l'instant change. Sans son pendant, un
// vert ici pourrait tout aussi bien signifier que rien ne descend jamais.
//
// Le front, lui, ne descend pas : la premiere surutilisation passe en Hold
// (ecart E8 du rapport, mesure du 2026-08-18). Le test ne le suppose donc pas.
TEST(RateControlBrake, DesRapportsDePerteRapprochesNeDescendentQuUneFois)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, /*from=*/100000, /*durationMs=*/70000);
	ForceOveruseViaRtt(estimator, ssrc, now);
	const DWORD apresFront = estimator.GetEstimatedBitrate();
	ASSERT_GT(apresFront, 0u) << "prérequis : une estimation existe";

	// Dix rapports dans les 100 ms qui suivent, le flux continuant d'arriver : le
	// frein les écarte. Sans les paquets, le débit mesuré s'effondrerait et la
	// clause « chute de moitié » s'ouvrirait — à raison, mais ce n'est pas ce
	// qu'on teste, et en production les paquets ne s'arrêtent pas.
	int descentes = 0;
	DWORD precedente = apresFront;
	for (int i = 1; i <= 10; ++i)
	{
		estimator.Update(ssrc, now + i * 10, /*ts=*/now + i * 10, kFrameBytes, /*mark=*/true);
		estimator.UpdateLost(ssrc, 50, now + i * 10);
		const DWORD courante = estimator.GetEstimatedBitrate();
		if (courante < precedente) ++descentes;
		precedente = courante;
	}

	EXPECT_LE(descentes, 1)
		<< "dix rapports en 100 ms ont produit " << descentes
		<< " descentes, de " << apresFront << " à " << precedente << " b/s";
}

// Le frein ne doit pas rendre sourd : passé le délai d'une réaction, la descente
// suivante doit avoir lieu. Sinon on aurait échangé une sur-réaction contre une
// absence de réaction.
TEST(RateControlBrake, LeFreinLaissePasserLaReactionSuivante)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, /*from=*/100000, /*durationMs=*/70000);
	ForceOveruseViaRtt(estimator, ssrc, now);
	const DWORD apresFront = estimator.GetEstimatedBitrate();
	ASSERT_GT(apresFront, 0u) << "prérequis : le front a bien fait descendre";

	// 500 ms plus tard : bien au-delà de clamp(rtt, 10, 200).
	estimator.UpdateLost(ssrc, 50, now + 500);
	EXPECT_LT(estimator.GetEstimatedBitrate(), apresFront)
		<< "le frein bloque une descente séparée d'une demi-seconde";
}

// E4. Au-dela de 1,5 x l'entrant, l'ancien code posait current = currentBitRate :
// un gel dont on ne sortait plus, ni vers le haut ni vers le bas. Mesure du
// 2026-08-18 : estimation immobile a 3841 kb/s pendant 90 s pour 2465 kb/s
// recus. C'est ce gel qui rendait la re-montee inobservable en boucle fermee.
// Contrat du temoin : un plafond GLISSANT, que l'estimation suit.
TEST(RateControlBrake, LEstimationSuitLePlafondAuLieuDeGeler)
{
	RemoteRateEstimator estimator;
	const DWORD ssrc = 0x1234;

	// Une source genereuse, le temps que l'estimation monte et bute au plafond.
	QWORD now = FeedRegular(estimator, ssrc, /*from=*/100000, /*durationMs=*/90000);
	const DWORD hautPlafond = estimator.GetEstimatedBitrate();
	ASSERT_GT(hautPlafond, 0u) << "prérequis : une estimation existe";

	// La source tombe de moitié : le plafond descend avec elle, donc
	// l'estimation aussi. Sous l'ancien gel, elle ne bougeait plus du tout.
	for (QWORD end = now + 60000; now < end; now += kFrameMs * 2)
		estimator.Update(ssrc, now, /*ts=*/now, kFrameBytes, /*mark=*/true);

	EXPECT_LT(estimator.GetEstimatedBitrate(), hautPlafond)
		<< "estimation figée à " << hautPlafond
		<< " kb/s alors que la source a été divisée par deux";
}


// E2. Sous surutilisation continue, l'etat restait Decrease : aucune transition
// ne l'en sortait. Le retour au calme le faisait passer a Hold, et il fallait un
// SECOND tick Normal pour relancer la montee — sur un lien qui alterne, deux
// ticks Normal consecutifs n'arrivent jamais. Mesure du 2026-08-19, boucle
// ouverte : estimation figee 17 s a 871 kb/s pendant que 1500 a 1860 kb/s
// passaient reellement. Contrat du temoin (aimd_rate_control.cc:310-311,
// « Stay on hold until the pipes are cleared ») : la descente laisse l'etat en
// Hold, donc UN SEUL retour au calme suffit a relancer la montee.
TEST(RateControlBrake, UnSeulRetourAuCalmeRelanceLaMontee)
{
	RemoteRateEstimator estimator;
	BitrateCapture capture;
	estimator.AddListener(&capture);
	const DWORD ssrc = 0x1234;

	QWORD now = FeedRegular(estimator, ssrc, /*from=*/100000, /*durationMs=*/70000);
	ForceOveruseViaRtt(estimator, ssrc, now);
	const size_t debut = capture.targets.size();

	// L'hypothese RTT vit EpisodicTtlMs puis expire faute de confirmation : un
	// tick AIMD descend pendant qu'elle vit, les suivants voient le calme.
	FeedRegular(estimator, ssrc, now, RemoteRateControl::EpisodicTtlMs + 3000);

	// Le creux est la premiere consigne minimale publiee apres la
	// surutilisation. Le tick SUIVANT est le premier au calme : il doit deja
	// remonter. Sans la correction, la machine passe ce tick a sortir de
	// Decrease (Decrease -> Hold) et republie le creux a l'identique — c'est le
	// second tick Normal qui montait, et un lien qui alterne n'en offre jamais
	// deux de suite.
	ASSERT_GT(capture.targets.size(), debut) << "prérequis : des ticks ont eu lieu";
	auto premier = capture.targets.begin() + debut;
	auto creux = std::min_element(premier, capture.targets.end());
	ASSERT_LT(*creux, *std::max_element(premier, capture.targets.end()))
		<< "prérequis : la surutilisation a fait descendre";
	ASSERT_NE(creux + 1, capture.targets.end())
		<< "prérequis : au moins un tick apres le creux";
	EXPECT_GT(*(creux + 1), *creux)
		<< "consigne restée à " << *creux
		<< " b/s au tick suivant le creux : la montée attend un second tick";
}


} // namespace
