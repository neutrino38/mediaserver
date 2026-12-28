/**
 * test_remote_rate_estimator.cpp — la machine AIMD de RemoteRateEstimator :
 * suivi du débit, plafond fenêtré, frein, listeners.
 *
 * L'estimateur est pur : on le nourrit de paquets synthétiques à horloge
 * SIMULÉE via l'overload Update(ssrc, now, ts, size, mark), et on observe
 * l'estimation par un Listener de capture. Mécanismes : docs/RATE-CONTROL.md.
 * Chaque test affirme le comportement CORRECT et fait garde-fou.
 *
 *     make check-ratecontrol
 */
#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <list>
#include <thread>
#include <unistd.h>
#include <vector>

#include "rtp.h"
#include "remoterateestimator.h"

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
