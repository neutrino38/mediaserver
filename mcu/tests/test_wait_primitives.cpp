/**
 * test_wait_primitives.cpp — les primitives d'attente partagées (wait.h,
 * waitqueue.h), bâties sur std::mutex / std::condition_variable.
 *
 * Ce sont les briques d'attente des threads du mediaserver : files
 * d'événements, Worker, VideoPipe. Sémantiques figées ici :
 *
 *   - Wait::Signal() sans waiter est PERDU : pure variable de condition, aucun
 *     état mémorisé ;
 *   - WaitQueue::Wait() re-teste la file avant de dormir : un Add() qui précède
 *     le Wait() n'est jamais perdu (contrairement à Wait::Signal) ;
 *   - Cancel() est COLLANT : tout Wait ultérieur échoue, même file non vide,
 *     jusqu'à Reset() ; il réveille TOUS les waiters ;
 *   - le descripteur de poll de Wait ne perd pas un Signal antérieur au poll ;
 *   - le destructeur annule PUIS draine les waiters ;
 *   - WaitQueue::Skip() sur file vide est un no-op.
 *
 * Le jitter buffer RTPBuffer n'est pas bâti sur ::Wait : test_rtpbuffer.cpp.
 * Les seuils temporels sont larges pour rester déterministes sur machine
 * chargée.
 */
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include <poll.h>

#include "wait.h"
#include "waitqueue.h"

namespace {

typedef std::chrono::steady_clock Clock;

// Millisecondes écoulées depuis t0.
static long ElapsedMs(const Clock::time_point& t0)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
}

// =============================================================================
// Wait (wait.h) — attente signalable/annulable avec timeout
// =============================================================================

TEST(WaitPrimitive, TimesOutWhenNotSignaled)
{
	Wait w;
	Clock::time_point t0 = Clock::now();
	// Personne ne signale : échec après ~150 ms.
	EXPECT_FALSE(w.WaitSignal(150));
	long ms = ElapsedMs(t0);
	EXPECT_GE(ms, 100);
	EXPECT_LT(ms, 5000);
}

TEST(WaitPrimitive, WakesOnSignalFromOtherThread)
{
	Wait w;
	std::thread signaler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Signal();
	});
	Clock::time_point t0 = Clock::now();
	EXPECT_TRUE(w.WaitSignal(5000));
	EXPECT_LT(ElapsedMs(t0), 4000);
	signaler.join();
}

// CARACTÉRISATION : un Signal() émis alors que personne n'attend est PERDU
// (aucun état mémorisé). Le WaitSignal qui suit attend son plein timeout.
// Toute migration vers std::condition_variable doit conserver (ou assumer de
// changer) cette sémantique.
TEST(WaitPrimitive, SignalBeforeWaitIsLost)
{
	Wait w;
	w.Signal();
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(w.WaitSignal(150));
	EXPECT_GE(ElapsedMs(t0), 100);
}

TEST(WaitPrimitive, CancelBeforeWaitFailsImmediately)
{
	Wait w;
	w.Cancel();
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(w.WaitSignal(5000));
	EXPECT_LT(ElapsedMs(t0), 1000);
}

TEST(WaitPrimitive, CancelUnblocksWaiter)
{
	Wait w;
	std::thread canceler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Cancel();
	});
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(w.WaitSignal(5000));
	EXPECT_LT(ElapsedMs(t0), 4000);
	canceler.join();
}

// Un Signal reçu pendant l'attente rend true même si un Cancel arrive après :
// l'issue dépend du premier événement. Ici Signal gagne.
TEST(WaitPrimitive, SignalThenCancelReportsSignal)
{
	Wait w;
	std::thread signaler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Signal();
	});
	EXPECT_TRUE(w.WaitSignal(5000));
	signaler.join();
	// Et après un Cancel, tout WaitSignal échoue.
	w.Cancel();
	EXPECT_FALSE(w.WaitSignal(100));
}

// Reset() réarme après un Cancel (sinon collant).
TEST(WaitPrimitive, ResetRearmsAfterCancel)
{
	Wait w;
	w.Cancel();
	EXPECT_FALSE(w.WaitSignal(50));

	w.Reset();
	std::thread signaler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Signal();
	});
	EXPECT_TRUE(w.WaitSignal(5000));
	signaler.join();
}

// WaitUntil/Locked : attente sur prédicat évalué sous le verrou, état partagé
// muté sous le même verrou.
TEST(WaitPrimitive, WaitUntilPredicateUnderLock)
{
	Wait w;
	int shared = 0;
	std::thread t([&]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Locked([&] { shared = 42; });
		w.Signal();
	});
	EXPECT_TRUE(w.WaitUntil(5000, [&] { return shared == 42; }));
	t.join();

	// Timeout si le prédicat ne devient jamais vrai.
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(w.WaitUntil(150, [] { return false; }));
	EXPECT_GE(ElapsedMs(t0), 100);

	// Annulé → false immédiat, même prédicat vrai.
	w.Cancel();
	EXPECT_FALSE(w.WaitUntil(5000, [] { return true; }));
}

// =============================================================================
// Wait + poll() — réveil par eventfd (GetPollFd/Drain), le remplaçant du
// pthread_kill(SIGIO) pour les boucles de transport
// =============================================================================

// Poll une milliseconde max sur le fd de réveil ; rend true si POLLIN.
static bool PollWake(int fd, int timeoutMs)
{
	pollfd p;
	p.fd = fd;
	p.events = POLLIN;
	p.revents = 0;
	return poll(&p, 1, timeoutMs) > 0 && (p.revents & POLLIN);
}

// LE test clé : contrairement au SIGIO historique (et à la sémantique cv de
// WaitSignal), un réveil émis AVANT l'entrée dans poll() n'est pas perdu —
// l'eventfd a une mémoire.
TEST(WaitPollFd, SignalBeforePollIsNotLost)
{
	Wait w;
	int fd = w.GetPollFd();
	ASSERT_GE(fd, 0);

	w.Signal();	// personne ne poll encore

	Clock::time_point t0 = Clock::now();
	EXPECT_TRUE(PollWake(fd, 5000));	// réveil immédiat quand même
	EXPECT_LT(ElapsedMs(t0), 1000);
}

TEST(WaitPollFd, SignalWakesBlockedPoll)
{
	Wait w;
	int fd = w.GetPollFd();
	ASSERT_GE(fd, 0);

	std::thread signaler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Signal();
	});
	Clock::time_point t0 = Clock::now();
	EXPECT_TRUE(PollWake(fd, 5000));
	EXPECT_LT(ElapsedMs(t0), 4000);
	signaler.join();
}

TEST(WaitPollFd, CancelWakesPollAndIsSticky)
{
	Wait w;
	int fd = w.GetPollFd();

	std::thread canceler([&w]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		w.Cancel();
	});
	EXPECT_TRUE(PollWake(fd, 5000));
	canceler.join();
	w.Drain();
	EXPECT_TRUE(w.IsCanceled());	// la boucle vérifie le flag après Drain
}

// Sans Drain, le poll suivant re-signalerait ; après Drain, il s'endort.
TEST(WaitPollFd, DrainClearsPendingWakeup)
{
	Wait w;
	int fd = w.GetPollFd();

	w.Signal();
	EXPECT_TRUE(PollWake(fd, 1000));
	EXPECT_TRUE(PollWake(fd, 0));	// toujours prêt : pas encore drainé
	w.Drain();
	EXPECT_FALSE(PollWake(fd, 100));	// purgé : plus rien
}

// Reset purge aussi un réveil en attente (réarmement complet).
TEST(WaitPollFd, ResetDrainsPendingWakeup)
{
	Wait w;
	int fd = w.GetPollFd();

	w.Cancel();		// écrit dans l'eventfd + cancel collant
	w.Reset();		// efface le cancel ET purge l'eventfd
	EXPECT_FALSE(w.IsCanceled());
	EXPECT_FALSE(PollWake(fd, 100));
}

// Le fd est stable (une seule création paresseuse).
TEST(WaitPollFd, PollFdIsStable)
{
	Wait w;
	EXPECT_EQ(w.GetPollFd(), w.GetPollFd());
}

// =============================================================================
// WaitQueue<T> (waitqueue.h) — file d'attente bloquante (T pointeur)
// =============================================================================

TEST(WaitQueuePrimitive, FifoOrderAndLength)
{
	static int a = 1, b = 2, c = 3;
	WaitQueue<int*> q;

	EXPECT_EQ(q.Length(), (DWORD)0);
	EXPECT_EQ(q.Pop(), (int*)NULL);	// Pop sur file vide = NULL
	EXPECT_EQ(q.Peek(), (int*)NULL);

	q.Add(&a);
	q.Add(&b);
	q.Add(&c);
	EXPECT_EQ(q.Length(), (DWORD)3);

	// Peek ne consomme pas.
	EXPECT_EQ(q.Peek(), &a);
	EXPECT_EQ(q.Length(), (DWORD)3);

	// Pop consomme en FIFO.
	EXPECT_EQ(q.Pop(), &a);
	EXPECT_EQ(q.Pop(), &b);
	EXPECT_EQ(q.Pop(), &c);
	EXPECT_EQ(q.Pop(), (int*)NULL);
	EXPECT_EQ(q.Length(), (DWORD)0);
}

TEST(WaitQueuePrimitive, ClearEmptiesQueue)
{
	static int a = 1, b = 2;
	WaitQueue<int*> q;
	q.Add(&a);
	q.Add(&b);
	q.Clear();
	EXPECT_EQ(q.Length(), (DWORD)0);
	EXPECT_EQ(q.Pop(), (int*)NULL);
}

// CARACTÉRISATION : contrairement à Wait::Signal, un Add qui précède le Wait
// n'est PAS perdu — Wait re-teste la file avant de dormir.
TEST(WaitQueuePrimitive, WaitReturnsImmediatelyWhenNonEmpty)
{
	static int a = 1;
	WaitQueue<int*> q;
	q.Add(&a);
	Clock::time_point t0 = Clock::now();
	EXPECT_TRUE(q.Wait(5000));
	EXPECT_LT(ElapsedMs(t0), 1000);
	EXPECT_EQ(q.Pop(), &a);
}

TEST(WaitQueuePrimitive, WaitTimesOutOnEmptyQueue)
{
	WaitQueue<int*> q;
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(q.Wait(150));
	long ms = ElapsedMs(t0);
	EXPECT_GE(ms, 100);
	EXPECT_LT(ms, 5000);
}

TEST(WaitQueuePrimitive, WaitWakesOnAddFromOtherThread)
{
	static int a = 42;
	WaitQueue<int*> q;
	std::thread producer([&q]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		q.Add(&a);
	});
	Clock::time_point t0 = Clock::now();
	EXPECT_TRUE(q.Wait(5000));
	EXPECT_LT(ElapsedMs(t0), 4000);
	EXPECT_EQ(q.Pop(), &a);
	producer.join();
}

// CARACTÉRISATION : Cancel est collant. Tout Wait ultérieur échoue MÊME si la
// file n'est pas vide (Pop direct fonctionne toujours) ; Reset() efface le
// cancel ET vide la file.
TEST(WaitQueuePrimitive, CancelSticksUntilReset)
{
	static int a = 1;
	WaitQueue<int*> q;

	// Cancel débloque un waiter.
	std::thread canceler([&q]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		q.Cancel();
	});
	EXPECT_FALSE(q.Wait(5000));
	canceler.join();
	EXPECT_TRUE(q.IsCanceled());

	// Wait échoue immédiatement, y compris file non vide.
	q.Add(&a);
	Clock::time_point t0 = Clock::now();
	EXPECT_FALSE(q.Wait(5000));
	EXPECT_LT(ElapsedMs(t0), 1000);
	// … mais Pop direct rend l'élément.
	EXPECT_EQ(q.Peek(), &a);

	// Reset : cancel effacé ET file vidée (l'élément est perdu).
	q.Reset();
	EXPECT_FALSE(q.IsCanceled());
	EXPECT_EQ(q.Length(), (DWORD)0);
	EXPECT_FALSE(q.Wait(100));	// file vide → timeout normal
}

// Producteur/consommateur : rien n'est perdu, l'ordre est respecté.
TEST(WaitQueuePrimitive, ProducerConsumerKeepsOrderAndCount)
{
	enum { N = 500 };
	static int values[N];
	for (int i = 0; i < N; ++i)
		values[i] = i;

	WaitQueue<int*> q;
	std::thread producer([&q]() {
		for (int i = 0; i < N; ++i)
		{
			q.Add(&values[i]);
			if (i % 64 == 0)
				std::this_thread::yield();
		}
	});

	for (int i = 0; i < N; ++i)
	{
		ASSERT_TRUE(q.Wait(5000)) << "élément " << i << " jamais arrivé";
		int* v = q.Pop();
		ASSERT_NE(v, (int*)NULL);
		EXPECT_EQ(*v, i);
	}
	EXPECT_EQ(q.Length(), (DWORD)0);
	producer.join();
}
// =============================================================================
// Garde-fous des défauts corrigés
// =============================================================================

// CIBLE : Cancel() doit réveiller TOUS les waiters (l'implémentation historique
// fait pthread_cond_signal = un seul ; les autres attendent leur plein timeout).
TEST(WaitPrimitive, CancelWakesAllWaiters)
{
	Wait w;
	std::atomic<long> elapsed[3];
	std::atomic<int> result[3];
	std::thread th[3];
	for (int i = 0; i < 3; ++i)
	{
		elapsed[i] = -1;
		th[i] = std::thread([&w, &elapsed, &result, i]() {
			Clock::time_point t0 = Clock::now();
			result[i] = w.WaitSignal(3000) ? 1 : 0;
			elapsed[i] = ElapsedMs(t0);
		});
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	w.Cancel();
	for (int i = 0; i < 3; ++i)
		th[i].join();
	for (int i = 0; i < 3; ++i)
	{
		EXPECT_EQ(result[i].load(), 0) << "waiter " << i;
		EXPECT_LT(elapsed[i].load(), 1500) << "waiter " << i << " a attendu son plein timeout";
	}
}

TEST(WaitQueuePrimitive, CancelWakesAllWaiters)
{
	WaitQueue<int*> q;
	std::atomic<long> elapsed[3];
	std::thread th[3];
	for (int i = 0; i < 3; ++i)
	{
		elapsed[i] = -1;
		th[i] = std::thread([&q, &elapsed, i]() {
			Clock::time_point t0 = Clock::now();
			q.Wait(3000);
			elapsed[i] = ElapsedMs(t0);
		});
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	q.Cancel();
	for (int i = 0; i < 3; ++i)
		th[i].join();
	for (int i = 0; i < 3; ++i)
		EXPECT_LT(elapsed[i].load(), 1500) << "waiter " << i << " a attendu son plein timeout";
}

// CIBLE : détruire l'objet pendant qu'un waiter est dans WaitSignal doit être
// SÛR — le destructeur annule puis draine les waiters avant de libérer
// mutex/condition. (Historique : Signal + destroy immédiat = UB.)
TEST(WaitPrimitive, DestroyWhileWaiterInsideIsSafe)
{
	Wait* w = new Wait();
	std::atomic<int> result{-1};
	std::atomic<long> waited{-1};
	std::thread waiter([&]() {
		Clock::time_point t0 = Clock::now();
		result = w->WaitSignal(4000) ? 1 : 0;
		waited = ElapsedMs(t0);
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	delete w;	// doit annuler + drainer, pas détruire sous le waiter
	waiter.join();
	EXPECT_EQ(result.load(), 0);	// réveillé en « annulé »
	EXPECT_LT(waited.load(), 2000);	// sans attendre le plein timeout
}

TEST(WaitQueuePrimitive, DestroyWhileWaiterInsideIsSafe)
{
	WaitQueue<int*>* q = new WaitQueue<int*>();
	std::atomic<int> result{-1};
	std::atomic<long> waited{-1};
	std::thread waiter([&]() {
		Clock::time_point t0 = Clock::now();
		result = q->Wait(4000) ? 1 : 0;
		waited = ElapsedMs(t0);
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	delete q;
	waiter.join();
	EXPECT_EQ(result.load(), 0);
	EXPECT_LT(waited.load(), 2000);
}

// CIBLE : Skip() sur file vide doit être un no-op (historique : pop_front d'une
// liste vide = UB) ; sur file non vide il élimine la tête.
TEST(WaitQueuePrimitive, SkipOnEmptyIsSafeAndSkipsHead)
{
	static int a = 1, b = 2;
	WaitQueue<int*> q;
	q.Skip();			// file vide : ne doit rien faire
	EXPECT_EQ(q.Length(), (DWORD)0);

	q.Add(&a);
	q.Add(&b);
	q.Skip();			// élimine la tête (a)
	EXPECT_EQ(q.Length(), (DWORD)1);
	EXPECT_EQ(q.Pop(), &b);
}

// Tempête producteurs multiples : rien n'est perdu (l'ordre inter-producteurs
// n'est pas défini, on compte).
TEST(WaitQueuePrimitive, MultipleProducersLoseNothing)
{
	enum { P = 4, PER = 100 };
	static int values[P * PER];
	WaitQueue<int*> q;
	std::thread producers[P];
	for (int t = 0; t < P; ++t)
		producers[t] = std::thread([&q, t]() {
			for (int i = 0; i < PER; ++i)
			{
				values[t * PER + i] = t * PER + i;
				q.Add(&values[t * PER + i]);
				if (i % 16 == 0)
					std::this_thread::yield();
			}
		});

	int got = 0;
	while (got < P * PER)
	{
		ASSERT_TRUE(q.Wait(5000)) << "après " << got << " éléments";
		while (int* v = q.Pop())
		{
			ASSERT_NE(v, (int*)NULL);
			++got;
		}
	}
	EXPECT_EQ(got, P * PER);
	for (int t = 0; t < P; ++t)
		producers[t].join();
}

} // namespace
