/**
 * test_rtpbuffer.cpp — le jitter buffer réordonnanceur (rtpbuffer.h).
 *
 * Comportement figé :
 *   - livraison en séquence, trou livré après maxWaitTime, paquet tardif
 *     détruit (Add()==false), resynchro au 21e hors-séquence ;
 *   - remise à zéro sur changement de SSRC, file vide comprise (le dernier
 *     SSRC vu est mémorisé) ; HurryUp() court-circuite l'attente du trou ;
 *   - un doublon de numéro de séquence est livré une fois et ne fuit pas ;
 *   - l'attente d'un trou est passive : elle ne brûle pas le CPU ;
 *   - la file est bornée en durée d'arrivées (MaxQueuedMs) ;
 *   - Wait(timeoutMs) rend la main à l'échéance sans rien perdre.
 *
 * RTPBuffer n'est pas bâti sur ::Wait : ses tests vivent hors de
 * test_wait_primitives.cpp. Les seuils temporels sont larges pour rester
 * déterministes sur machine chargée.
 */
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <ctime>
#include <thread>

#include "rtpbuffer.h"

namespace {

typedef std::chrono::steady_clock Clock;

// Millisecondes écoulées depuis t0.
static long ElapsedMs(const Clock::time_point& t0)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
}

// =============================================================================
// RTPBuffer (rtpbuffer.h) — jitter buffer réordonnanceur
// =============================================================================

// Fabrique un paquet audio minimal. RTPBuffer prend possession du paquet
// (delete sur drop) ; les paquets rendus par Wait() sont à libérer par nous.
static RTPTimedPacket* MakePacket(WORD seq, DWORD ssrc = 0x11111111)
{
	RTPTimedPacket* rtp = new RTPTimedPacket(MediaFrame::Audio, 0);
	rtp->SetSeqNum(seq);
	rtp->SetSSRC(ssrc);
	return rtp;
}

TEST(RtpBufferPrimitive, InOrderDeliveryImmediate)
{
	RTPBuffer buf;	// maxWaitTime = 0 : aucune attente de réordonnancement
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	EXPECT_TRUE(buf.Add(MakePacket(2)));
	EXPECT_TRUE(buf.Add(MakePacket(3)));

	for (WORD expected = 1; expected <= 3; ++expected)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL);
		EXPECT_EQ(p->GetSeqNum(), expected);
		delete p;
	}
}

// Arrivée 1,3,2 : le buffer rend 1,2,3 (le 2 arrive avant qu'on réclame le
// suivant, aucune attente nécessaire).
TEST(RtpBufferPrimitive, ReordersOutOfOrderArrival)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(2000);
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	EXPECT_TRUE(buf.Add(MakePacket(3)));
	EXPECT_TRUE(buf.Add(MakePacket(2)));

	for (WORD expected = 1; expected <= 3; ++expected)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL);
		EXPECT_EQ(p->GetSeqNum(), expected);
		delete p;
	}
}

// Trou définitif (le 2 ne viendra jamais) : le 3 est livré quand même, après
// ~maxWaitTime compté depuis son ARRIVÉE.
TEST(RtpBufferPrimitive, GapDeliveredAfterMaxWaitTime)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(200);
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	RTPPacket* p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 1);
	delete p;

	EXPECT_TRUE(buf.Add(MakePacket(3)));	// il manque le 2
	Clock::time_point t0 = Clock::now();
	p = buf.Wait();
	long ms = ElapsedMs(t0);
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 3);
	EXPECT_GE(ms, 100);	// a bien attendu (marge sous les 200 ms nominaux)
	EXPECT_LT(ms, 5000);
	delete p;
}

// Paquet plus vieux que le prochain attendu : détruit, Add() rend false.
TEST(RtpBufferPrimitive, LatePacketIsDropped)
{
	RTPBuffer buf;
	EXPECT_TRUE(buf.Add(MakePacket(5)));
	RTPPacket* p = buf.Wait();	// next = 6
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	EXPECT_FALSE(buf.Add(MakePacket(3)));	// 3 < 6 : tardif, droppé
}

// Au 21e paquet hors séquence consécutif, le buffer se resynchronise et
// accepte le paquet.
TEST(RtpBufferPrimitive, ResyncsAfterTwentyOutOfSequence)
{
	RTPBuffer buf;
	EXPECT_TRUE(buf.Add(MakePacket(100)));
	RTPPacket* p = buf.Wait();	// next = 101
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	for (int i = 0; i < 20; ++i)
		EXPECT_FALSE(buf.Add(MakePacket(3))) << "itération " << i;

	// 21e : resynchro (next oublié), le paquet entre.
	EXPECT_TRUE(buf.Add(MakePacket(3)));
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 3);
	delete p;
}

// Changement de SSRC avec un paquet encore en file : la séquence attendue est
// oubliée, le flux repart sur la nouvelle source.
TEST(RtpBufferPrimitive, SsrcChangeWithPendingPacketResets)
{
	RTPBuffer buf;
	EXPECT_TRUE(buf.Add(MakePacket(100, 0xAAAA)));
	EXPECT_TRUE(buf.Add(MakePacket(101, 0xAAAA)));
	RTPPacket* p = buf.Wait();	// rend 100, next = 101, le 101 reste en file
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 100);
	delete p;

	// Nouvelle source, numérotation repartie plus bas : accepté (reset).
	EXPECT_TRUE(buf.Add(MakePacket(5, 0xBBBB)));
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 5);
	delete p;
	buf.Cancel();	// ne pas bloquer sur le 101 restant
}

// CIBLE (défaut historique corrigé) : le changement de SSRC est détecté MÊME
// file vide — le dernier SSRC vu est mémorisé, il n'est plus lu depuis la
// file. L'ancienne implémentation droppait ce paquet comme « tardif ».
TEST(RtpBufferPrimitive, SsrcChangeOnEmptyBufferIsAccepted)
{
	RTPBuffer buf;
	EXPECT_TRUE(buf.Add(MakePacket(100, 0xAAAA)));
	RTPPacket* p = buf.Wait();	// next = 101, file vide
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	// Nouvelle source, numérotation plus basse : acceptée (resynchro).
	EXPECT_TRUE(buf.Add(MakePacket(5, 0xBBBB)));
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 5);
	delete p;
}

// HurryUp : vide le buffer sans attendre le comblement des trous.
TEST(RtpBufferPrimitive, HurryUpBypassesReorderWait)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(5000);
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	RTPPacket* p = buf.Wait();	// next = 2
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	EXPECT_TRUE(buf.Add(MakePacket(9)));	// trou 2..8
	buf.HurryUp();
	Clock::time_point t0 = Clock::now();
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 9);
	EXPECT_LT(ElapsedMs(t0), 1000);	// pas d'attente des 5000 ms
	delete p;
}

// LE scénario central du jitter buffer : Wait() bloque sur un trou (le 2
// manque), et le paquet manquant arrive PENDANT l'attente → il est livré
// aussitôt, sans attendre le plein maxWaitTime.
TEST(RtpBufferPrimitive, MissingPacketArrivingDuringWaitIsDeliveredImmediately)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(5000);
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	RTPPacket* p = buf.Wait();	// next = 2
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	EXPECT_TRUE(buf.Add(MakePacket(3)));	// le 2 manque encore
	std::thread straggler([&buf]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		buf.Add(MakePacket(2));	// le retardataire arrive pendant le Wait
	});

	Clock::time_point t0 = Clock::now();
	p = buf.Wait();
	long ms = ElapsedMs(t0);
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 2);	// livré dès son arrivée…
	EXPECT_LT(ms, 2000);		// …pas au bout des 5000 ms
	delete p;
	straggler.join();

	p = buf.Wait();			// puis le 3, sans attente (seq == next)
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 3);
	delete p;
}

// Un tardif injecté PENDANT qu'un Wait bloque sur un trou est éliminé sans
// perturber ni l'ordre ni la livraison du reste.
TEST(RtpBufferPrimitive, LatePacketDuringWaitDoesNotDisruptOrder)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(400);
	EXPECT_TRUE(buf.Add(MakePacket(5)));
	RTPPacket* p = buf.Wait();	// next = 6
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	EXPECT_TRUE(buf.Add(MakePacket(8)));	// trou : 6 et 7 manquent
	std::thread mixed([&buf]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		buf.Add(MakePacket(3));	// tardif (3 < 6) : droppé
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		buf.Add(MakePacket(6));	// le 6 arrive, le 7 jamais
	});

	p = buf.Wait();			// le 6, dès son arrivée
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 6);
	delete p;
	mixed.join();

	p = buf.Wait();			// le 8, après ~maxWaitTime (7 abandonné)
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 8);
	delete p;
	// Le tardif 3 n'apparaît jamais : plus rien en file.
	EXPECT_EQ(buf.Length(), (DWORD)0);
}

// Doublon de numéro de séquence : livré UNE seule fois (l'écriture dans la map
// écrase l'entrée). DÉFAUT documenté : l'ancien pointeur est écrasé SANS
// delete → fuite mémoire silencieuse sur doublon, à corriger à la migration.
TEST(RtpBufferPrimitive, DuplicateSeqDeliveredOnce)
{
	RTPBuffer buf;
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	EXPECT_TRUE(buf.Add(MakePacket(2)));
	EXPECT_TRUE(buf.Add(MakePacket(2)));	// doublon (fuite de l'original)
	EXPECT_TRUE(buf.Add(MakePacket(3)));

	for (WORD expected = 1; expected <= 3; ++expected)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL);
		EXPECT_EQ(p->GetSeqNum(), expected);
		delete p;
	}
	EXPECT_EQ(buf.Length(), (DWORD)0);	// pas de second « 2 » fantôme
}

// Passage du cycle 16 bits (65534, 65535, 0, 1) : l'ordre suit le numéro de
// séquence ÉTENDU (cycles<<16 | seq), comme le pose RTPSession à la réception.
TEST(RtpBufferPrimitive, SequenceWrapAcrossCycles)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(2000);
	RTPTimedPacket* p1 = MakePacket(65534); p1->SetSeqCycles(0);
	RTPTimedPacket* p2 = MakePacket(65535); p2->SetSeqCycles(0);
	RTPTimedPacket* p3 = MakePacket(0);     p3->SetSeqCycles(1);
	RTPTimedPacket* p4 = MakePacket(1);     p4->SetSeqCycles(1);
	// Arrivée en désordre de part et d'autre du wrap.
	EXPECT_TRUE(buf.Add(p1));
	EXPECT_TRUE(buf.Add(p3));
	EXPECT_TRUE(buf.Add(p2));
	EXPECT_TRUE(buf.Add(p4));

	const WORD expected[4] = { 65534, 65535, 0, 1 };
	for (int i = 0; i < 4; ++i)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL);
		EXPECT_EQ(p->GetSeqNum(), expected[i]) << "position " << i;
		delete p;
	}
}

// Rafale produite en désordre local (paires permutées) pendant que le
// consommateur lit : tout ressort strictement en séquence, rien n'est perdu.
TEST(RtpBufferPrimitive, ShuffledStreamComesOutInOrder)
{
	enum { N = 200 };
	RTPBuffer buf;
	buf.SetMaxWaitTime(1000);

	// Amorce : consommer le 1 pour fixer next=2 AVANT le désordre — sinon le
	// tout premier Wait (next==-1) livre ce qu'il trouve et le test dépendrait
	// de la course producteur/consommateur.
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	RTPPacket* first = buf.Wait();
	ASSERT_NE(first, (RTPPacket*)NULL);
	EXPECT_EQ(first->GetSeqNum(), 1);
	delete first;

	std::thread producer([&buf]() {
		// 3,2, 5,4, 7,6… : chaque paire arrive permutée.
		for (WORD base = 2; base + 1 <= N; base += 2)
		{
			buf.Add(MakePacket(base + 1));
			buf.Add(MakePacket(base));
			if (base % 16 == 2)
				std::this_thread::yield();
		}
	});

	// Les paires produisent 2..N-1 (base+1 <= N avec base pair).
	for (WORD expected = 2; expected < N; ++expected)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL) << "paquet " << expected << " jamais livré";
		ASSERT_EQ(p->GetSeqNum(), expected);
		delete p;
	}
	producer.join();
	EXPECT_EQ(buf.Length(), (DWORD)0);
}

TEST(RtpBufferPrimitive, CancelUnblocksWait)
{
	RTPBuffer buf;
	std::thread canceler([&buf]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		buf.Cancel();
	});
	Clock::time_point t0 = Clock::now();
	RTPPacket* p = buf.Wait();
	EXPECT_EQ(p, (RTPPacket*)NULL);
	EXPECT_LT(ElapsedMs(t0), 4000);
	canceler.join();

	// Cancel est collant jusqu'à Reset : Wait rend NULL immédiatement,
	// même avec un paquet en file.
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	EXPECT_EQ(buf.Wait(), (RTPPacket*)NULL);

	// Reset(false) : réarme sans vider ; le paquet est alors livré.
	buf.Reset(false);
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 1);
	delete p;
}

// =============================================================================
// Garde-fous des défauts corrigés
// =============================================================================

// CPU consommée par CE thread (et lui seul), en ms.
static long ThreadCpuMs()
{
	timespec ts;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

// Paquet instrumenté : compteur d'instances vivantes (le dtor de RTPPacket est
// virtuel, le delete du buffer passe donc bien par ici).
struct TrackedPacket : public RTPTimedPacket
{
	static inline std::atomic<int> alive{0};
	TrackedPacket(WORD seq, DWORD ssrc = 0x11111111)
		: RTPTimedPacket(MediaFrame::Audio, 0)
	{
		SetSeqNum(seq);
		SetSSRC(ssrc);
		++alive;
	}
	~TrackedPacket() override { --alive; }
};

// CIBLE : plus de fuite sur doublon de numéro de séquence (l'implémentation
// historique écrasait le pointeur en map sans delete).
TEST(RtpBufferPrimitive, DuplicateDoesNotLeak)
{
	TrackedPacket::alive = 0;
	{
		RTPBuffer buf;
		EXPECT_TRUE(buf.Add(new TrackedPacket(1)));
		EXPECT_TRUE(buf.Add(new TrackedPacket(2)));
		buf.Add(new TrackedPacket(2));	// doublon
		EXPECT_TRUE(buf.Add(new TrackedPacket(3)));

		for (WORD expected = 1; expected <= 3; ++expected)
		{
			RTPPacket* p = buf.Wait();
			ASSERT_NE(p, (RTPPacket*)NULL);
			EXPECT_EQ(p->GetSeqNum(), expected);
			delete p;
		}
		EXPECT_EQ(buf.Length(), (DWORD)0);
	}
	// Tout ce qui est entré est sorti ou a été détruit par le buffer.
	EXPECT_EQ(TrackedPacket::alive.load(), 0);
}

// Le destructeur libère les paquets encore en file (déjà vrai : filet).
TEST(RtpBufferPrimitive, DestructorFreesPendingPackets)
{
	TrackedPacket::alive = 0;
	{
		RTPBuffer buf;
		EXPECT_TRUE(buf.Add(new TrackedPacket(1)));
		EXPECT_TRUE(buf.Add(new TrackedPacket(2)));
		EXPECT_TRUE(buf.Add(new TrackedPacket(3)));
	}
	EXPECT_EQ(TrackedPacket::alive.load(), 0);
}

// CIBLE : l'attente de comblement d'un trou doit être PASSIVE. L'implémentation
// historique calcule son échéance en mélangeant ms et µs → timedwait toujours
// expiré → spin : ~300 ms de CPU pour 300 ms d'attente.
TEST(RtpBufferPrimitive, GapWaitDoesNotBurnCpu)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(300);
	EXPECT_TRUE(buf.Add(MakePacket(1)));
	RTPPacket* p = buf.Wait();	// next = 2
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	EXPECT_TRUE(buf.Add(MakePacket(3)));	// le 2 manque
	Clock::time_point t0 = Clock::now();
	long cpu0 = ThreadCpuMs();
	p = buf.Wait();				// bloque ~300 ms
	long cpuMs = ThreadCpuMs() - cpu0;
	long wallMs = ElapsedMs(t0);
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 3);
	EXPECT_GE(wallMs, 100);			// on a bien attendu…
	EXPECT_LT(cpuMs, 100);			// …sans brûler le CPU
	delete p;
}

// =============================================================================
// RTPBuffer — borne de profondeur (lot 0 de jsr309_transcode_sans_thread.md)
// =============================================================================
//
// La file n'était bornée par RIEN : `Add` empilait sans limite. Tant que le
// consommateur suivait, personne ne le voyait ; le chantier « transcodeurs sans
// thread » met décodage et encodage sur le thread qui consomme cette file, donc
// le retard s'y accumulera. La borne est en DURÉE d'arrivées (MaxQueuedMs), pas
// en nombre de paquets : c'est la latence qui compte, pas la mémoire.
//
// `SetTime` permet de dater les arrivées à la main : les tests ne dorment pas.

static RTPTimedPacket* MakePacketAt(WORD seq, QWORD arrivalMs, DWORD ssrc = 0x11111111)
{
	RTPTimedPacket* rtp = MakePacket(seq, ssrc);
	rtp->SetTime(arrivalMs);
	return rtp;
}

// Un consommateur à l'arrêt : 200 paquets à 20 ms d'intervalle couvrent 4 s.
// Seuls les 500 dernières millisecondes doivent rester.
// --- Attente bornée (lot 3 du chantier RTP-REACTOR) -------------------------
//
// `Wait(0)` garde la sémantique historique, figée par les tests ci-dessus.
// `Wait(timeoutMs)` rend la main à l'échéance sans rien perdre.

TEST(RtpBufferPrimitive, BoundedWaitTimesOutOnEmptyBuffer)
{
	RTPBuffer buf;

	QWORD before = getTime();
	RTPPacket* p = buf.Wait(100);
	QWORD elapsedMs = (getTime() - before)/1000;

	EXPECT_EQ(p, (RTPPacket*)NULL);
	EXPECT_GE(elapsedMs, (QWORD)80)  << "l attente doit vraiment attendre";
	EXPECT_LT(elapsedMs, (QWORD)900) << "et rendre la main a l echeance";
}

TEST(RtpBufferPrimitive, BoundedWaitDeliversAPacketArrivingBeforeTheDeadline)
{
	RTPBuffer buf;

	std::thread producer([&buf] {
		std::this_thread::sleep_for(std::chrono::milliseconds(60));
		buf.Add(MakePacket(1));
	});

	QWORD before = getTime();
	RTPPacket* p = buf.Wait(3000);
	QWORD elapsedMs = (getTime() - before)/1000;
	producer.join();

	ASSERT_NE(p, (RTPPacket*)NULL) << "le paquet arrive avant l echeance doit sortir";
	EXPECT_EQ(p->GetSeqNum(), 1);
	EXPECT_LT(elapsedMs, (QWORD)1000) << "sans attendre l echeance de l appelant";
	delete p;
}

// La borne de l'appelant ne doit pas faire PERDRE un paquet retenu par la
// fenêtre de réordonnancement : elle rend la main, le paquet reste en file, et
// l'appel suivant le livre une fois la fenêtre écoulée.
TEST(RtpBufferPrimitive, BoundedWaitKeepsAHeldPacketForTheNextCall)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(300);

	//Livrer le 1 fixe `next` a 2 : le 3 est alors un trou a combler.
	buf.Add(MakePacket(1));
	RTPPacket* first = buf.Wait(500);
	ASSERT_NE(first, (RTPPacket*)NULL);
	delete first;

	buf.Add(MakePacket(3));

	//Borne courte : la tete est retenue, on rend NULL sans la consommer.
	EXPECT_EQ(buf.Wait(50), (RTPPacket*)NULL);
	EXPECT_EQ(buf.Length(), (DWORD)1) << "le paquet retenu doit rester en file";

	//Une fois la fenetre ecoulee, il sort.
	RTPPacket* held = buf.Wait(1000);
	ASSERT_NE(held, (RTPPacket*)NULL);
	EXPECT_EQ(held->GetSeqNum(), 3);
	delete held;
}

TEST(RtpBufferPrimitive, DeepQueueDropsTheOldest)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(0);

	const QWORD t0 = 1000000;
	for (WORD seq = 1; seq <= 200; ++seq)
		ASSERT_TRUE(buf.Add(MakePacketAt(seq, t0 + (QWORD)(seq - 1) * 20)));

	// 500 ms à 20 ms par paquet : au plus 26 paquets (la borne est stricte sur
	// l'âge, pas sur le compte).
	EXPECT_LE(buf.Length(), (DWORD)26)
		<< "la file doit rester bornee a " << RTPBuffer::MaxQueuedMs << " ms d'arrivees";
	EXPECT_GT(buf.Length(), (DWORD)0);

	// Ce qui reste est bien la FIN du flux, pas son début.
	RTPPacket* p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_GT(p->GetSeqNum(), 170)
		<< "ce sont les plus ANCIENS qui partent, la tete de file";
	delete p;
}

// Un flux normalement consommé ne perd rien : la borne ne doit pas se
// déclencher sur une file peu profonde.
TEST(RtpBufferPrimitive, ShallowQueueLosesNothing)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(0);

	const QWORD t0 = 1000000;
	for (WORD seq = 1; seq <= 10; ++seq)
		ASSERT_TRUE(buf.Add(MakePacketAt(seq, t0 + (QWORD)(seq - 1) * 20)));

	EXPECT_EQ(buf.Length(), (DWORD)10);
	for (WORD expected = 1; expected <= 10; ++expected)
	{
		RTPPacket* p = buf.Wait();
		ASSERT_NE(p, (RTPPacket*)NULL);
		EXPECT_EQ(p->GetSeqNum(), expected);
		delete p;
	}
}

// Jeter la tête resynchronise : sans cela, `next` désignerait un paquet détruit
// et le Wait suivant patienterait maxWaitTime sur un trou que rien ne comblera.
TEST(RtpBufferPrimitive, DroppingTheHeadResyncsInsteadOfWaitingForIt)
{
	RTPBuffer buf;
	buf.SetMaxWaitTime(5000);

	const QWORD t0 = 1000000;
	ASSERT_TRUE(buf.Add(MakePacketAt(1, t0)));
	RTPPacket* p = buf.Wait();	// next = 2
	ASSERT_NE(p, (RTPPacket*)NULL);
	delete p;

	// Le 2 arrive et reste bloqué (personne ne consomme), puis le temps passe.
	ASSERT_TRUE(buf.Add(MakePacketAt(2, t0)));
	ASSERT_TRUE(buf.Add(MakePacketAt(3, t0 + RTPBuffer::MaxQueuedMs + 1)));

	EXPECT_EQ(buf.Length(), (DWORD)1) << "le 2 est trop vieux, il part";

	Clock::time_point start = Clock::now();
	p = buf.Wait();
	ASSERT_NE(p, (RTPPacket*)NULL);
	EXPECT_EQ(p->GetSeqNum(), 3);
	EXPECT_LT(ElapsedMs(start), 1000) << "aucune attente : la file s'est resynchronisee";
	delete p;
}

} // namespace
