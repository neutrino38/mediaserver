/**
 * test_overuse_detector.cpp — le détecteur de surutilisation par flux
 * (RemoteRateControl) : scénarios par phases et invariants du filtre de Kalman.
 *
 * Le détecteur est pur : on le nourrit d'images synthétiques à horloge
 * SIMULÉE. Une ligne de la table de scénarios est une suite de phases
 * (régulier, à-coup, dérive, gigue, GOP, pertes), chacune suivie de ce qu'elle
 * doit laisser. Mécanismes : docs/RATE-CONTROL.md.
 *
 *     make check-ratecontrol
 */
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <vector>

#include "rtp.h"
#include "remoterateestimator.h"
#include "remoteratecontrol.h"

namespace {

// Cadence vidéo simulée : 30 images/s de 1250 octets = 300 kb/s.
const DWORD kFrameMs    = 33;
const DWORD kFrameBytes = 1250;
const DWORD kTargetBps  = kFrameBytes * 8 * 1000 / kFrameMs; // ~303 kb/s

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

} // namespace
