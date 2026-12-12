/**
 * test_rtmp.cpp — la couche chunk et la couche message RTMP (rtmpchunk.h,
 * rtmpmessage.h).
 *
 * Trois registres :
 *  - Chunk : la machine à états de dé-chunking de l'ancien harnais rtmptest,
 *    pilotée par des chunks que produit RTMPChunkOutputStream::GetNextChunk().
 *    On asserte le réassemblage : un gros message découpé (en-tête type 0 puis
 *    continuations type 3), deux messages consécutifs sur le même chunk stream
 *    (en-têtes type 1/2/3), une commande AMF (connect).
 *  - Trames média : le contrat Serialize → Parse de RTMPAudioFrame et
 *    RTMPVideoFrame, en-têtes étendus AAC (AACPacketType) et AVC (type +
 *    composition TS) compris.
 *  - Suite ADVERSE (chantier 5) : RTMP arrive en TCP avant toute autorisation
 *    applicative. Un client choisit librement le type de message, sa longueur
 *    (trois octets, jusqu'à 16 Mo) et sa découpe en chunks. Les cas sont ceux
 *    qu'un client honnête ne produit jamais : message de longueur nulle, trame
 *    média vide, flux de chunks dont l'état n'a pas été ouvert. GuardedBuffer
 *    prouve qu'aucun octet n'est lu hors du tampon.
 *
 *     ./tests/runtests --gtest_filter='Rtmp*'
 *
 * Les courses de threads RTMP ont leurs fichiers : test_rtmp_threads.cpp et
 * test_rtmp_container_races.cpp.
 */
#include <gtest/gtest.h>
#include <cstring>
#include <map>
#include <vector>

#include "guardedbuffer.h"
#include "rtmp.h"
#include "rtmpchunk.h"
#include "rtmpmessage.h"

namespace {

// ---- Machine à états de dé-chunking, reprise de rtmptest.cpp -----------------
// Parse un flux de chunks (sans poignée de main) et renvoie les RTMPMessage*
// réassemblés. L'appelant prend possession des messages (à delete).
// maxChunkSize doit correspondre à celui utilisé à l'émission (comme le ferait
// un message SetChunkSize dans un vrai échange).
enum State { CHUNK_HEADER_WAIT, CHUNK_TYPE_WAIT, CHUNK_EXT_TIMESTAMP_WAIT, CHUNK_DATA_WAIT };

void ParseChunkStream(BYTE* data, DWORD size, DWORD maxChunkSize,
		      std::vector<RTMPMessage*>& out)
{
	State state = CHUNK_HEADER_WAIT;

	RTMPChunkBasicHeader header;
	RTMPChunkType0 type0;
	RTMPChunkType1 type1;
	RTMPChunkType2 type2;
	RTMPExtendedTimestamp extts;

	std::map<DWORD, RTMPChunkInputStream*> chunkInputStreams;
	RTMPChunkInputStream* chunkInputStream = NULL;
	DWORD chunkStreamId = 0;
	DWORD chunkLen = 0;
	int len = 0;

	BYTE* buffer = data;
	DWORD bufferSize = size;

	//Garde-fou : chaque octet est consommé au plus par un petit nombre d'itérations
	//(transitions d'état sans consommation incluses). Au-delà, on abandonne — un
	//test échouera alors sur le compte de messages plutôt que de figer la suite.
	long guard = (long)size * 8 + 256;

	while (bufferSize > 0 && guard-- > 0)
	{
		switch (state)
		{
			case CHUNK_HEADER_WAIT:
				len = header.Parse(buffer, bufferSize);
				buffer += len;
				bufferSize -= len;
				if (header.IsParsed())
				{
					type0.Reset();
					type1.Reset();
					type2.Reset();
					extts.Reset();
					state = CHUNK_TYPE_WAIT;
				}
				break;

			case CHUNK_TYPE_WAIT:
			{
				chunkStreamId = header.GetStreamId();
				auto it = chunkInputStreams.find(chunkStreamId);
				if (it == chunkInputStreams.end())
				{
					chunkInputStream = new RTMPChunkInputStream();
					chunkInputStreams[chunkStreamId] = chunkInputStream;
				} else
					chunkInputStream = it->second;

				switch (header.GetFmt())
				{
					case 0:
						len = type0.Parse(buffer, bufferSize);
						if (type0.IsParsed())
						{
							chunkInputStream->SetMessageLength(type0.GetMessageLength());
							chunkInputStream->SetMessageTypeId(type0.GetMessageTypeId());
							chunkInputStream->SetMessageStreamId(type0.GetMessageStreamId());
							if (type0.GetTimestamp() != 0xFFFFFF)
							{
								chunkInputStream->SetTimestamp(type0.GetTimestamp());
								chunkInputStream->SetTimestampDelta(0);
								state = CHUNK_DATA_WAIT;
							} else
								state = CHUNK_EXT_TIMESTAMP_WAIT;
							chunkInputStream->StartChunkData();
							chunkLen = 0;
						}
						break;
					case 1:
						len = type1.Parse(buffer, bufferSize);
						if (type1.IsParsed())
						{
							chunkInputStream->SetMessageLength(type1.GetMessageLength());
							chunkInputStream->SetMessageTypeId(type1.GetMessageTypeId());
							if (type1.GetTimestampDelta() != 0xFFFFFF)
							{
								chunkInputStream->SetTimestampDelta(type1.GetTimestampDelta());
								chunkInputStream->IncreaseTimestampWithDelta();
								state = CHUNK_DATA_WAIT;
							} else
								state = CHUNK_EXT_TIMESTAMP_WAIT;
							chunkInputStream->StartChunkData();
							chunkLen = 0;
						}
						break;
					case 2:
						len = type2.Parse(buffer, bufferSize);
						if (type2.IsParsed())
						{
							if (type2.GetTimestampDelta() != 0xFFFFFF)
							{
								chunkInputStream->SetTimestampDelta(type2.GetTimestampDelta());
								chunkInputStream->IncreaseTimestampWithDelta();
								state = CHUNK_DATA_WAIT;
							} else
								state = CHUNK_EXT_TIMESTAMP_WAIT;
							chunkInputStream->StartChunkData();
							chunkLen = 0;
						}
						break;
					case 3:
						len = 0;
						chunkInputStream->IncreaseTimestampWithDelta();
						chunkInputStream->StartChunkData();
						state = CHUNK_DATA_WAIT;
						chunkLen = 0;
						break;
				}
				buffer += len;
				bufferSize -= len;
				break;
			}

			case CHUNK_EXT_TIMESTAMP_WAIT:
				len = extts.Parse(buffer, bufferSize);
				buffer += len;
				bufferSize -= len;
				if (extts.IsParsed())
				{
					if (header.GetFmt() == 1)
					{
						chunkInputStream->SetTimestamp(extts.GetTimestamp());
						chunkInputStream->SetTimestampDelta(0);
					} else {
						chunkInputStream->SetTimestampDelta(extts.GetTimestamp());
						chunkInputStream->IncreaseTimestampWithDelta();
					}
					state = CHUNK_DATA_WAIT;
				}
				break;

			case CHUNK_DATA_WAIT:
			{
				//On ne consomme au plus que ce qu'il reste dans le chunk courant.
				DWORD remaining = (maxChunkSize && maxChunkSize > chunkLen)
						? maxChunkSize - chunkLen : bufferSize;
				len = bufferSize < remaining ? bufferSize : remaining;
				if (!len)
					break;
				len = chunkInputStream->Parse(buffer, len);
				chunkLen += len;
				buffer += len;
				bufferSize -= len;
				if (chunkInputStream->IsParsed())
				{
					//Message complet : on le récupère et on repart sur un en-tête.
					out.push_back(chunkInputStream->GetMessage());
					state = CHUNK_HEADER_WAIT;
					header.Reset();
				}
				else if (maxChunkSize && chunkLen == maxChunkSize)
				{
					//Fin du chunk courant mais message incomplet : le chunk suivant
					//commence par un nouvel en-tête de base (fmt 3, continuation).
					//C'est la transition qui manquait à rtmptest.cpp (boucle infinie
					//sur les messages plus grands que maxChunkSize).
					state = CHUNK_HEADER_WAIT;
					header.Reset();
				}
				break;
			}
		}
	}

	//Clean chunk streams (the messages are handed to the caller)
	for (auto& kv : chunkInputStreams)
		delete kv.second;
}

// Sérialise tous les messages en attente d'un output stream vers un buffer plat.
DWORD SerializeChunks(RTMPChunkOutputStream& os, BYTE* wire, DWORD wireCap, DWORD maxChunkSize)
{
	DWORD wireLen = 0;
	while (os.HasData())
	{
		DWORD n = os.GetNextChunk(wire + wireLen, wireCap - wireLen, maxChunkSize);
		if (!n)
			break;
		wireLen += n;
	}
	return wireLen;
}

std::vector<BYTE> MakePayload(DWORD n, BYTE seed)
{
	std::vector<BYTE> v(n);
	for (DWORD i = 0; i < n; ++i)
		v[i] = (BYTE)(seed + i);
	return v;
}

RTMPMessage* MakeAudioMessage(DWORD streamId, QWORD ts, const std::vector<BYTE>& payload)
{
	RTMPAudioFrame* audio = new RTMPAudioFrame(ts, payload.size());
	audio->SetAudioCodec(RTMPAudioFrame::SPEEX);
	audio->SetSoundRate(RTMPAudioFrame::RATE11khz);
	audio->SetSamples16Bits(true);
	audio->SetStereo(false);
	audio->SetAudioFrame(payload.data(), payload.size());
	return new RTMPMessage(streamId, ts, (RTMPMediaFrame*)audio);
}

} // namespace

// Un gros message audio, forcé sur plusieurs chunks (type 0 + continuations type 3).
TEST(RtmpChunk, LargeMessageSplitAndReassembled)
{
	const DWORD chunkStreamId = 4;
	const DWORD streamId = 1;
	const DWORD maxChunkSize = 128;
	auto payload = MakePayload(300, 0x20); // > 2 * maxChunkSize → 3 chunks

	RTMPChunkOutputStream os(chunkStreamId);
	os.SendMessage(MakeAudioMessage(streamId, 1000, payload));

	BYTE wire[8192];
	DWORD wireLen = SerializeChunks(os, wire, sizeof(wire), maxChunkSize);
	ASSERT_GT(wireLen, payload.size()); // en-têtes de chunk présents

	std::vector<RTMPMessage*> msgs;
	ParseChunkStream(wire, wireLen, maxChunkSize, msgs);

	ASSERT_EQ(msgs.size(), 1u);
	RTMPMessage* got = msgs[0];
	EXPECT_EQ(got->GetType(), RTMPMessage::Audio);
	EXPECT_EQ(got->GetStreamId(), streamId);
	ASSERT_TRUE(got->IsMedia());
	RTMPMediaFrame* frame = got->GetMediaFrame();
	ASSERT_NE(frame, nullptr);
	ASSERT_EQ(frame->GetMediaSize(), payload.size());
	EXPECT_EQ(0, memcmp(frame->GetMediaData(), payload.data(), payload.size()));

	for (auto* m : msgs) delete m;
}

// Deux messages consécutifs sur le même chunk stream (émission via en-têtes
// compacts type 1/2/3), tous deux réassemblés correctement.
TEST(RtmpChunk, ConsecutiveMessagesSameStream)
{
	const DWORD chunkStreamId = 5;
	const DWORD streamId = 1;
	const DWORD maxChunkSize = 4096; // pas de découpage : messages courts

	auto p1 = MakePayload(60, 0x10);
	auto p2 = MakePayload(60, 0x90);

	RTMPChunkOutputStream os(chunkStreamId);
	os.SendMessage(MakeAudioMessage(streamId, 1000, p1));
	os.SendMessage(MakeAudioMessage(streamId, 1040, p2));

	BYTE wire[8192];
	DWORD wireLen = SerializeChunks(os, wire, sizeof(wire), maxChunkSize);

	std::vector<RTMPMessage*> msgs;
	ParseChunkStream(wire, wireLen, maxChunkSize, msgs);

	ASSERT_EQ(msgs.size(), 2u);
	ASSERT_EQ(msgs[0]->GetMediaFrame()->GetMediaSize(), p1.size());
	EXPECT_EQ(0, memcmp(msgs[0]->GetMediaFrame()->GetMediaData(), p1.data(), p1.size()));
	ASSERT_EQ(msgs[1]->GetMediaFrame()->GetMediaSize(), p2.size());
	EXPECT_EQ(0, memcmp(msgs[1]->GetMediaFrame()->GetMediaData(), p2.data(), p2.size()));

	for (auto* m : msgs) delete m;
}

// Un message de commande AMF (connect) traversant la couche chunk.
TEST(RtmpChunk, CommandMessageRoundTrip)
{
	const DWORD chunkStreamId = 3;
	const DWORD streamId = 0; // les commandes NetConnection vont sur le stream 0
	const DWORD maxChunkSize = 128;

	AMFObject* params = new AMFObject();
	params->AddProperty(L"app", L"live");
	params->AddProperty(L"tcUrl", L"rtmp://localhost/live");
	RTMPCommandMessage* cmd = new RTMPCommandMessage(L"connect", 1.0, params, NULL);

	RTMPChunkOutputStream os(chunkStreamId);
	os.SendMessage(new RTMPMessage(streamId, 0, cmd));

	BYTE wire[8192];
	DWORD wireLen = SerializeChunks(os, wire, sizeof(wire), maxChunkSize);

	std::vector<RTMPMessage*> msgs;
	ParseChunkStream(wire, wireLen, maxChunkSize, msgs);

	ASSERT_EQ(msgs.size(), 1u);
	RTMPMessage* got = msgs[0];
	EXPECT_EQ(got->GetType(), RTMPMessage::Command);
	ASSERT_TRUE(got->IsCommandMessage());
	RTMPCommandMessage* parsed = got->GetCommandMessage();
	ASSERT_NE(parsed, nullptr);
	EXPECT_EQ(parsed->GetName(), std::wstring(L"connect"));
	EXPECT_DOUBLE_EQ(parsed->GetTransId(), 1.0);
	AMFData* gotParams = parsed->GetParams();
	ASSERT_NE(gotParams, nullptr);
	ASSERT_EQ(gotParams->GetType(), AMFData::Object);
	EXPECT_EQ((std::wstring)((AMFObject*)gotParams)->GetProperty(L"app"), std::wstring(L"live"));

	for (auto* m : msgs) delete m;
}

// ===========================================================================
// Trames média
// ===========================================================================

TEST(RtmpAudio, SpeexRoundTrip)
{
	auto payload = MakePayload(40, 0x10);

	RTMPAudioFrame in(1000, payload.size());
	in.SetAudioCodec(RTMPAudioFrame::SPEEX);
	in.SetSoundRate(RTMPAudioFrame::RATE11khz);
	in.SetSamples16Bits(true);
	in.SetStereo(false);
	ASSERT_EQ(in.SetAudioFrame(payload.data(), payload.size()), payload.size());

	BYTE buffer[256];
	DWORD len = in.Serialize(buffer, sizeof(buffer));
	ASSERT_GT(len, 0u);
	ASSERT_EQ(len, in.GetSize());
	EXPECT_EQ(len, payload.size() + 1); // 1 octet d'en-tête, pas d'AAC

	RTMPAudioFrame out(0, payload.size());
	ASSERT_EQ(out.Parse(buffer, len), len);
	EXPECT_EQ(out.GetAudioCodec(), RTMPAudioFrame::SPEEX);
	EXPECT_EQ(out.GetSoundRate(), RTMPAudioFrame::RATE11khz);
	ASSERT_EQ(out.GetMediaSize(), payload.size());
	EXPECT_EQ(0, memcmp(out.GetMediaData(), payload.data(), payload.size()));
}

TEST(RtmpAudio, AacRoundTripHasExtraHeader)
{
	auto payload = MakePayload(32, 0x40);

	RTMPAudioFrame in(2000, payload.size());
	in.SetAudioCodec(RTMPAudioFrame::AAC);
	in.SetSoundRate(RTMPAudioFrame::RATE44khz);
	in.SetSamples16Bits(true);
	in.SetStereo(true);
	in.SetAACPacketType(RTMPAudioFrame::AACRaw);
	ASSERT_EQ(in.SetAudioFrame(payload.data(), payload.size()), payload.size());

	BYTE buffer[256];
	DWORD len = in.Serialize(buffer, sizeof(buffer));
	ASSERT_GT(len, 0u);
	EXPECT_EQ(len, payload.size() + 2); // en-tête + octet AACPacketType

	RTMPAudioFrame out(0, payload.size());
	ASSERT_EQ(out.Parse(buffer, len), len);
	EXPECT_EQ(out.GetAudioCodec(), RTMPAudioFrame::AAC);
	EXPECT_EQ(out.GetAACPacketType(), RTMPAudioFrame::AACRaw);
	ASSERT_EQ(out.GetMediaSize(), payload.size());
	EXPECT_EQ(0, memcmp(out.GetMediaData(), payload.data(), payload.size()));
}

TEST(RtmpVideo, AvcRoundTrip)
{
	auto payload = MakePayload(80, 0x01);

	RTMPVideoFrame in(3000, payload.size());
	in.SetVideoCodec(RTMPVideoFrame::AVC);
	in.SetFrameType(RTMPVideoFrame::INTRA);
	in.SetAVCType(RTMPVideoFrame::AVCNALU);
	in.SetAVCTS(0x010203);
	ASSERT_EQ(in.SetVideoFrame(payload.data(), payload.size()), payload.size());

	BYTE buffer[256];
	DWORD len = in.Serialize(buffer, sizeof(buffer));
	ASSERT_GT(len, 0u);
	ASSERT_EQ(len, in.GetSize());
	EXPECT_EQ(len, payload.size() + 1 + 4); // en-tête FLV + 4 octets AVC

	RTMPVideoFrame out(0, payload.size());
	ASSERT_EQ(out.Parse(buffer, len), len);
	EXPECT_EQ(out.GetVideoCodec(), RTMPVideoFrame::AVC);
	EXPECT_EQ(out.GetFrameType(), RTMPVideoFrame::INTRA);
	EXPECT_EQ(out.GetAVCType(), RTMPVideoFrame::AVCNALU);
	EXPECT_EQ(out.GetAVCTS(), 0x010203u);
	ASSERT_EQ(out.GetMediaSize(), payload.size());
	EXPECT_EQ(0, memcmp(out.GetMediaData(), payload.data(), payload.size()));
}

TEST(RtmpVideo, NonAvcRoundTripNoExtraHeader)
{
	auto payload = MakePayload(50, 0x80);

	RTMPVideoFrame in(4000, payload.size());
	in.SetVideoCodec(RTMPVideoFrame::VP6);
	in.SetFrameType(RTMPVideoFrame::INTER);
	ASSERT_EQ(in.SetVideoFrame(payload.data(), payload.size()), payload.size());

	BYTE buffer[256];
	DWORD len = in.Serialize(buffer, sizeof(buffer));
	ASSERT_GT(len, 0u);
	EXPECT_EQ(len, payload.size() + 1); // seulement l'en-tête FLV

	RTMPVideoFrame out(0, payload.size());
	ASSERT_EQ(out.Parse(buffer, len), len);
	EXPECT_EQ(out.GetVideoCodec(), RTMPVideoFrame::VP6);
	EXPECT_EQ(out.GetFrameType(), RTMPVideoFrame::INTER);
	ASSERT_EQ(out.GetMediaSize(), payload.size());
	EXPECT_EQ(0, memcmp(out.GetMediaData(), payload.data(), payload.size()));
}

// ===========================================================================
// Suite adverse
// ===========================================================================

// ---------------------------------------------------------------------------
// Message
// ---------------------------------------------------------------------------

// Les messages AMF3 sautent un premier octet nul — en le lisant AVANT de
// vérifier qu'il existe. Sur un message annoncé de longueur nulle, la longueur
// restante à parser vaut zéro : l'octet lu est hors du tampon, et la longueur
// transmise au parseur AMF (`len - 1`) vaut alors quatre milliards.
TEST(RtmpMessage, UnMessageAmf3DeLongueurNulleNeLitPasSonPremierOctet)
{
	BYTE payload[4] = { 0x00, 0x00, 0x00, 0x00 };
	GuardedBuffer guarded(payload, sizeof(payload));
	ASSERT_TRUE(guarded.IsValid());

	EXPECT_EXIT({
		RTMPMessage msg(1, 0, RTMPMessage::CommandAMF3, (DWORD)0);
		//Le chunk n'apporte rien : `left` vaut zéro.
		msg.Parse(guarded.data() + guarded.Size(), 0);
		_exit(0);
	}, ::testing::ExitedWithCode(0), "");
}

TEST(RtmpMessage, UnMessageDeDonneesAmf3DeLongueurNulleNeLitPasSonPremierOctet)
{
	BYTE payload[4] = { 0x00, 0x00, 0x00, 0x00 };
	GuardedBuffer guarded(payload, sizeof(payload));
	ASSERT_TRUE(guarded.IsValid());

	EXPECT_EXIT({
		RTMPMessage msg(1, 0, RTMPMessage::DataAMF3, (DWORD)0);
		msg.Parse(guarded.data() + guarded.Size(), 0);
		_exit(0);
	}, ::testing::ExitedWithCode(0), "");
}

// Non-régression : un message de commande AMF0 ordinaire reste parsé.
TEST(RtmpMessage, UneCommandeAmf0ResteParsee)
{
	//AMF0 : chaîne "close", nombre 0, null.
	std::vector<BYTE> body;
	body.push_back(0x02); body.push_back(0x00); body.push_back(0x05);
	body.push_back('c'); body.push_back('l'); body.push_back('o');
	body.push_back('s'); body.push_back('e');
	body.push_back(0x00);
	for (int i = 0; i < 8; ++i)
		body.push_back(0x00); //double 0
	body.push_back(0x05);     //null

	RTMPMessage msg(1, 0, RTMPMessage::Command, (DWORD)body.size());
	EXPECT_EQ(body.size(), msg.Parse(body.data(), body.size()));
	ASSERT_TRUE(msg.IsParsed());
	ASSERT_TRUE(msg.IsCommandMessage());
	RTMPCommandMessage* cmd = msg.GetCommandMessage();
	ASSERT_TRUE(cmd != NULL);
	EXPECT_EQ(std::wstring(L"close"), cmd->GetName());
}

// ---------------------------------------------------------------------------
// Trames média
// ---------------------------------------------------------------------------

// Une trame vidéo de taille nulle : le premier octet (codec et type d'image)
// était lu, puis la taille restante décrémentée sous zéro.
TEST(RtmpMediaFrame, UneTrameVideoVideNeLitRien)
{
	BYTE payload[4] = { 0x17, 0x01, 0x00, 0x00 };
	GuardedBuffer guarded(payload, sizeof(payload));
	ASSERT_TRUE(guarded.IsValid());

	EXPECT_EXIT({
		RTMPVideoFrame frame(0, (DWORD)1024);
		frame.Parse(guarded.data() + guarded.Size(), 0);
		_exit(0);
	}, ::testing::ExitedWithCode(0), "");
}

// Non-régression : une trame AVC ordinaire garde son en-tête et sa charge.
TEST(RtmpMediaFrame, UneTrameAvcResteParsee)
{
	BYTE payload[9] = { 0x17, 0x01, 0x00, 0x00, 0x00, 0xAA, 0xBB, 0xCC, 0xDD };

	RTMPVideoFrame frame(0, (DWORD)1024);
	EXPECT_EQ(sizeof(payload), frame.Parse(payload, sizeof(payload)));
	EXPECT_EQ(RTMPVideoFrame::AVC, frame.GetVideoCodec());
	EXPECT_EQ(RTMPVideoFrame::INTRA, frame.GetFrameType());
	EXPECT_EQ(4u, frame.GetMediaSize());
}

// ---------------------------------------------------------------------------
// Flux de chunks entrant
// ---------------------------------------------------------------------------

// Le flux n'a pas encore ouvert de message (StartChunkData) : ni le parsing ni
// la récupération du message ne doivent déréférencer ce qui n'existe pas.
TEST(RtmpChunkInput, UnFluxSansMessageOuvertNeDereferenceRien)
{
	EXPECT_EXIT({
		RTMPChunkInputStream stream;
		BYTE data[8];
		memset(data, 0, sizeof(data));
		stream.Parse(data, sizeof(data));
		stream.GetMessage();
		_exit(0);
	}, ::testing::ExitedWithCode(0), "");
}
