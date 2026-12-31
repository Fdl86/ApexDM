// Keep Windows headers lean and conflict-free with raylib
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#ifdef HAVE_EOS_SDK
#include "eos_sdk.h"
#include "eos_init.h"
#include "eos_common.h"
#include "eos_connect.h"
#include "eos_lobby.h"
#include "eos_p2p.h"
#include "eos_rtc.h"
#include "eos_rtc_audio.h"
#include "Windows/eos_Windows.h"
#include "eos_logging.h"
#endif

#if __has_include("eos_config_local.h") && !defined(APEX_NO_LOCAL_EOS) // See dev\zip.ps1
#include "eos_config_local.h"
#endif

#include "hidden_text.h"
#include "net.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace game {

namespace {

constexpr uint8_t kProtoMagic0 = 'A';
constexpr uint8_t kProtoMagic1 = 'D';
constexpr uint8_t kProtoVer    = 19; // 19: mortar and wider look; 18: uneven edge of the cities and voice; 17: new cities and new look together
constexpr const char* kEosLobbyBucket = "APEXDM:V1";

enum MsgType : uint8_t {
    MsgHello           = 1,
    MsgLobbySnapshot   = 2,
    MsgClientUpdate    = 3,
    MsgStartRace       = 4,
    MsgCarStateBatch   = 5,
    MsgReturnToLobby   = 7,
    MsgPing            = 8,
    MsgPong            = 9,
    MsgLeave           = 10,
    MsgQuickChat       = 11,
    MsgServerQuery     = 12,
    MsgServerInfo      = 13,
    MsgDmFire          = 14,
    MsgDmEvent         = 15,
    MsgDmEventAck      = 16,
    MsgDmScoreSync     = 17,
    MsgDmTraffic       = 18,
    MsgDmPeds          = 19,
    MsgVoiceFlags      = 20, // Client to host: its VoiceFlag
    MsgVoiceRoster     = 21  // Host to all: who is who in the voice room of Epic
};

#pragma pack(push, 1)
struct PacketHeader {
    uint8_t magic0;
    uint8_t magic1;
    uint8_t version;
    uint8_t type;
};

struct PayloadHello {
    uint8_t vehicle;
    uint64_t look; // LookCode
    char    name[16];
};

struct PayloadClientUpdate {
    uint8_t ready;
    uint8_t vehicle;
    uint64_t look; // LookCode
    char    name[16];
};

struct WireLobbyPlayer {
    int8_t  slot;
    uint8_t connected;
    uint8_t isHost;
    uint8_t ready;
    uint8_t vehicle;
    uint64_t look; // LookCode
    uint16_t pingMs;
    char    name[16];
};

struct WireRaceConfig {
    uint32_t matchTag;
    uint32_t dmCitySeed;
    uint16_t dmTimeLimitSec;
    uint8_t  dmKillLimit;
    uint8_t  dmBotCount;
    uint8_t  dmFormat;
    uint8_t  dmAmbiance;
    uint8_t  dmCity;
    uint8_t  dmFunctionalDamage;
    uint8_t  difficulty;
};

struct PayloadLobbySnapshot {
    uint8_t         assignedSlot;
    uint8_t         inRace;
    uint8_t         playerCount;
    uint8_t         pad;
    WireRaceConfig  cfg;
    WireLobbyPlayer players[8];
};

struct PayloadStartRace {
    uint8_t        assignedSlot;
    uint8_t        pad[3];
    WireRaceConfig cfg;
};

struct PayloadPing {
    float sentClock;
};

struct PayloadQuickChat {
    uint8_t senderSlot;
    uint8_t msgId;
    char    senderName[16];
};

struct PayloadServerQuery {
    uint32_t probeNonce;
    float    sentClock;
};

struct PayloadServerInfo {
    uint32_t       probeNonce;
    float          echoSentClock;
    uint8_t        playerCount;
    uint8_t        maxPlayers;
    uint8_t        inRace;
    uint8_t        hostVehicle;
    char           hostName[16];
    WireRaceConfig cfg;
};

// Deathmatch events: cumulative log, resent from the last acknowledged index (LAN UDP has no reliability)
struct PayloadDmEventHead {
    uint32_t matchTag;   // Rejects late packets from the previous match
    uint32_t firstIndex; // Position in the host log, or kDmUnreliableIndex
    uint8_t  count;
    uint8_t  pad[3];
};

struct PayloadDmEventAck {
    uint32_t matchTag;
    uint32_t nextIndex;
};

struct PayloadVoiceRoster {
    uint8_t flags[8];
    char    user[8][33]; // Epic identifiers, needed to tell the voices apart
};
#pragma pack(pop)

constexpr uint32_t kDmUnreliableIndex  = 0xFFFFFFFFu;
constexpr size_t   kDmEventsPerPacket  = 40;   // 40 * 24 bytes < EOS_P2P_MAX_PACKET_SIZE
constexpr float    kDmResendLanSec     = 0.10f;
constexpr float    kDmResendOnlineSec  = 0.50f;
constexpr size_t   kMaxQueuedDmPackets = 512;
static_assert(sizeof(PacketHeader) + sizeof(PayloadDmEventHead) + kDmEventsPerPacket * sizeof(NetDmEventPacket) <= 1100,
              "Deathmatch event packet too large");
std::string TrimStr(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

template <size_t N>
void CopyName(char (&dst)[N], const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    std::snprintf(dst, N, "%s", src);
}

static void EnforceNetRaceRules(NetRaceConfig& c) {
    c.difficulty       = static_cast<AIDifficulty>(std::clamp(static_cast<int>(c.difficulty), 0, 2));
    c.dmFormat         = static_cast<DmWinFormat>(std::clamp(static_cast<int>(c.dmFormat), 0, kDmWinFormatCount - 1));
    c.dmAmbiance       = static_cast<DmAmbiance>(std::clamp(static_cast<int>(c.dmAmbiance), 0, kDmAmbianceCount - 1));
    c.dmTimeLimitSec   = (c.dmTimeLimitSec == 180 || c.dmTimeLimitSec == 480) ? c.dmTimeLimitSec : 300;
    c.dmKillLimit      = (c.dmKillLimit == 10 || c.dmKillLimit == 25) ? c.dmKillLimit : 15;
    c.dmBotCount       = std::clamp(c.dmBotCount, 6, 12);
    c.dmCitySeed       = std::clamp(c.dmCitySeed, 1u, 99999u);
    c.dmCity           = static_cast<DmCity>(std::clamp(static_cast<int>(c.dmCity), 0, kDmCityCount - 1));
}

// Style of a player's car: a player who never touched the garage gets one of its own
static LookCode NetLook(uint64_t wire, int slot) {
    const LookCode look = CleanLook(static_cast<LookCode>(wire & static_cast<uint64_t>(kLookMask)));
    return (look & 0xFFFF) ? look : look | ((slot * 7919) & 0xFFFF);
}

#ifdef HAVE_EOS_SDK
static int eosSdkUsers = 0;
#endif

static DmArchetype ToArchetype(int v) {
    return static_cast<DmArchetype>(std::clamp(v, 0, kDmArchetypeCount - 1));
}

WireRaceConfig PackRaceConfig(const NetRaceConfig& c) {
    WireRaceConfig w{};
    w.matchTag         = c.matchTag;
    w.difficulty       = static_cast<uint8_t>(c.difficulty);
    w.dmFormat         = static_cast<uint8_t>(c.dmFormat);
    w.dmAmbiance       = static_cast<uint8_t>(c.dmAmbiance);
    w.dmCitySeed       = c.dmCitySeed;
    w.dmCity           = static_cast<uint8_t>(c.dmCity);
    w.dmTimeLimitSec   = static_cast<uint16_t>(c.dmTimeLimitSec);
    w.dmKillLimit      = static_cast<uint8_t>(c.dmKillLimit);
    w.dmBotCount       = static_cast<uint8_t>(c.dmBotCount);
    w.dmFunctionalDamage = c.dmFunctionalDamage ? 1 : 0;
    return w;
}

NetRaceConfig UnpackRaceConfig(const WireRaceConfig& w) {
    NetRaceConfig c{};
    c.matchTag         = w.matchTag;
    c.difficulty       = static_cast<AIDifficulty>(w.difficulty);
    c.dmFormat         = static_cast<DmWinFormat>(w.dmFormat);
    c.dmAmbiance       = static_cast<DmAmbiance>(w.dmAmbiance);
    c.dmCitySeed       = w.dmCitySeed;
    c.dmCity           = static_cast<DmCity>(w.dmCity);
    c.dmTimeLimitSec   = w.dmTimeLimitSec;
    c.dmKillLimit      = w.dmKillLimit;
    c.dmBotCount       = w.dmBotCount;
    c.dmFunctionalDamage = (w.dmFunctionalDamage != 0);
    EnforceNetRaceRules(c);
    return c;
}

static bool IsValidNetCarPacket(const NetCarPacket& cp) {
    return std::isfinite(cp.simTime)
        && std::isfinite(cp.px) && std::isfinite(cp.py) && std::isfinite(cp.pz)
        && std::isfinite(cp.vx) && std::isfinite(cp.vy) && std::isfinite(cp.vz)
        && std::isfinite(cp.yaw) && std::isfinite(cp.steer)
        && std::isfinite(cp.driftAmount)
        && std::fabs(cp.px) < 50000.0f && std::fabs(cp.py) < 5000.0f && std::fabs(cp.pz) < 50000.0f
        && std::fabs(cp.vx) < 300.0f && std::fabs(cp.vy) < 120.0f && std::fabs(cp.vz) < 300.0f;
}

static bool IsValidDmFire(const NetDmFirePacket& f) {
    const float dirLen = f.dx * f.dx + f.dy * f.dy + f.dz * f.dz;
    return f.weaponKind <= kNetFireLast
        && std::isfinite(f.px) && std::isfinite(f.py) && std::isfinite(f.pz)
        && std::fabs(f.px) < 2000.0f && std::fabs(f.py) < 500.0f && std::fabs(f.pz) < 2000.0f
        && std::isfinite(dirLen) && dirLen > 0.25f && dirLen < 4.0f;
}

static bool IsValidDmEvent(const NetDmEventPacket& e) {
    return e.kind >= static_cast<uint8_t>(DmNetEventKind::HitConfirm)
        && e.kind <= static_cast<uint8_t>(DmNetEventKind::MortarShell)
        && std::isfinite(e.px) && std::isfinite(e.py) && std::isfinite(e.pz)
        && std::fabs(e.px) < 2000.0f && std::fabs(e.py) < 2000.0f && std::fabs(e.pz) < 2000.0f;
}

#ifdef HAVE_EOS_SDK
struct EosApi {
    HMODULE dll = nullptr;
    bool loaded = false;

    decltype(&EOS_Initialize)                          Initialize = nullptr;
    decltype(&EOS_Shutdown)                            Shutdown = nullptr;
    decltype(&EOS_Platform_Create)                     Platform_Create = nullptr;
    decltype(&EOS_Platform_Release)                    Platform_Release = nullptr;
    decltype(&EOS_Platform_Tick)                       Platform_Tick = nullptr;
    decltype(&EOS_Platform_GetConnectInterface)        Platform_GetConnectInterface = nullptr;
    decltype(&EOS_Platform_GetLobbyInterface)          Platform_GetLobbyInterface = nullptr;
    decltype(&EOS_Platform_GetP2PInterface)            Platform_GetP2PInterface = nullptr;
    decltype(&EOS_EResult_ToString)                    EResult_ToString = nullptr;
    decltype(&EOS_ProductUserId_IsValid)               ProductUserId_IsValid = nullptr;

    decltype(&EOS_Connect_CreateDeviceId)              Connect_CreateDeviceId = nullptr;
    decltype(&EOS_Connect_DeleteDeviceId)              Connect_DeleteDeviceId = nullptr;
    decltype(&EOS_Connect_Login)                       Connect_Login = nullptr;

    decltype(&EOS_Lobby_CreateLobby)                   Lobby_CreateLobby = nullptr;
    decltype(&EOS_Lobby_DestroyLobby)                  Lobby_DestroyLobby = nullptr;
    decltype(&EOS_Lobby_JoinLobby)                     Lobby_JoinLobby = nullptr;
    decltype(&EOS_Lobby_JoinLobbyById)                 Lobby_JoinLobbyById = nullptr;
    decltype(&EOS_Lobby_LeaveLobby)                    Lobby_LeaveLobby = nullptr;
    decltype(&EOS_Lobby_UpdateLobbyModification)       Lobby_UpdateLobbyModification = nullptr;
    decltype(&EOS_Lobby_UpdateLobby)                   Lobby_UpdateLobby = nullptr;
    decltype(&EOS_Lobby_CreateLobbySearch)             Lobby_CreateLobbySearch = nullptr;
    decltype(&EOS_Lobby_CopyLobbyDetailsHandle)        Lobby_CopyLobbyDetailsHandle = nullptr;
    decltype(&EOS_LobbyModification_AddAttribute)      LobbyModification_AddAttribute = nullptr;
    decltype(&EOS_LobbyModification_Release)           LobbyModification_Release = nullptr;
    decltype(&EOS_LobbyDetails_GetLobbyOwner)          LobbyDetails_GetLobbyOwner = nullptr;
    decltype(&EOS_LobbyDetails_CopyInfo)               LobbyDetails_CopyInfo = nullptr;
    decltype(&EOS_LobbyDetails_Info_Release)           LobbyDetails_Info_Release = nullptr;
    decltype(&EOS_LobbyDetails_CopyAttributeByKey)     LobbyDetails_CopyAttributeByKey = nullptr;
    decltype(&EOS_Lobby_Attribute_Release)             Lobby_Attribute_Release = nullptr;
    decltype(&EOS_LobbyDetails_Release)                LobbyDetails_Release = nullptr;
    decltype(&EOS_LobbySearch_SetParameter)            LobbySearch_SetParameter = nullptr;
    decltype(&EOS_LobbySearch_SetMaxResults)           LobbySearch_SetMaxResults = nullptr;
    decltype(&EOS_LobbySearch_Find)                    LobbySearch_Find = nullptr;
    decltype(&EOS_LobbySearch_GetSearchResultCount)    LobbySearch_GetSearchResultCount = nullptr;
    decltype(&EOS_LobbySearch_CopySearchResultByIndex) LobbySearch_CopySearchResultByIndex = nullptr;
    decltype(&EOS_LobbySearch_Release)                 LobbySearch_Release = nullptr;

    decltype(&EOS_P2P_SendPacket)                      P2P_SendPacket = nullptr;
    decltype(&EOS_P2P_GetNextReceivedPacketSize)       P2P_GetNextReceivedPacketSize = nullptr;
    decltype(&EOS_P2P_ReceivePacket)                   P2P_ReceivePacket = nullptr;
    decltype(&EOS_P2P_AddNotifyPeerConnectionRequest)  P2P_AddNotifyPeerConnectionRequest = nullptr;
    decltype(&EOS_P2P_RemoveNotifyPeerConnectionRequest) P2P_RemoveNotifyPeerConnectionRequest = nullptr;
    decltype(&EOS_P2P_AcceptConnection)                P2P_AcceptConnection = nullptr;
    decltype(&EOS_P2P_CloseConnections)                P2P_CloseConnections = nullptr;

    // Voice: the game works without them
    bool voiceOk = false;
    decltype(&EOS_ProductUserId_ToString)              ProductUserId_ToString = nullptr;
    decltype(&EOS_ProductUserId_FromString)            ProductUserId_FromString = nullptr;
    decltype(&EOS_Platform_GetRTCInterface)            Platform_GetRTCInterface = nullptr;
    decltype(&EOS_RTC_GetAudioInterface)               RTC_GetAudioInterface = nullptr;
    decltype(&EOS_Lobby_JoinRTCRoom)                   Lobby_JoinRTCRoom = nullptr;
    decltype(&EOS_Lobby_LeaveRTCRoom)                  Lobby_LeaveRTCRoom = nullptr;
    decltype(&EOS_Lobby_GetRTCRoomName)                Lobby_GetRTCRoomName = nullptr;
    decltype(&EOS_Lobby_IsRTCRoomConnected)            Lobby_IsRTCRoomConnected = nullptr;
    decltype(&EOS_RTC_AddNotifyParticipantStatusChanged)    RTC_AddNotifyParticipantStatusChanged = nullptr;
    decltype(&EOS_RTC_RemoveNotifyParticipantStatusChanged) RTC_RemoveNotifyParticipantStatusChanged = nullptr;
    decltype(&EOS_RTCAudio_UpdateSending)              RTCAudio_UpdateSending = nullptr;
    decltype(&EOS_RTCAudio_SendAudio)                  RTCAudio_SendAudio = nullptr;
    decltype(&EOS_RTCAudio_AddNotifyAudioBeforeSend)      RTCAudio_AddNotifyAudioBeforeSend = nullptr;
    decltype(&EOS_RTCAudio_RemoveNotifyAudioBeforeSend)   RTCAudio_RemoveNotifyAudioBeforeSend = nullptr;
    decltype(&EOS_RTCAudio_AddNotifyAudioBeforeRender)    RTCAudio_AddNotifyAudioBeforeRender = nullptr;
    decltype(&EOS_RTCAudio_RemoveNotifyAudioBeforeRender) RTCAudio_RemoveNotifyAudioBeforeRender = nullptr;
    decltype(&EOS_RTCAudio_AddNotifyAudioInputState)      RTCAudio_AddNotifyAudioInputState = nullptr;
    decltype(&EOS_RTCAudio_RemoveNotifyAudioInputState)   RTCAudio_RemoveNotifyAudioInputState = nullptr;

    template <typename T>
    bool LoadSym(T& fn, const char* name) {
        FARPROC raw = GetProcAddress(dll, name);
        fn = reinterpret_cast<T>(reinterpret_cast<void*>(raw));
        return fn != nullptr;
    }

    bool Load(const std::string& dllPath) {
        if (loaded) return true;
        dll = LoadLibraryA(dllPath.c_str());
        if (!dll) dll = LoadLibraryA("EOSSDK-Win64-Shipping.dll");
        if (!dll) return false;

        bool ok = true;
        ok &= LoadSym(Initialize, "EOS_Initialize");
        ok &= LoadSym(Shutdown, "EOS_Shutdown");
        ok &= LoadSym(Platform_Create, "EOS_Platform_Create");
        ok &= LoadSym(Platform_Release, "EOS_Platform_Release");
        ok &= LoadSym(Platform_Tick, "EOS_Platform_Tick");
        ok &= LoadSym(Platform_GetConnectInterface, "EOS_Platform_GetConnectInterface");
        ok &= LoadSym(Platform_GetLobbyInterface, "EOS_Platform_GetLobbyInterface");
        ok &= LoadSym(Platform_GetP2PInterface, "EOS_Platform_GetP2PInterface");
        ok &= LoadSym(EResult_ToString, "EOS_EResult_ToString");
        ok &= LoadSym(ProductUserId_IsValid, "EOS_ProductUserId_IsValid");

        ok &= LoadSym(Connect_CreateDeviceId, "EOS_Connect_CreateDeviceId");
        ok &= LoadSym(Connect_DeleteDeviceId, "EOS_Connect_DeleteDeviceId");
        ok &= LoadSym(Connect_Login, "EOS_Connect_Login");

        ok &= LoadSym(Lobby_CreateLobby, "EOS_Lobby_CreateLobby");
        ok &= LoadSym(Lobby_DestroyLobby, "EOS_Lobby_DestroyLobby");
        ok &= LoadSym(Lobby_JoinLobby, "EOS_Lobby_JoinLobby");
        ok &= LoadSym(Lobby_JoinLobbyById, "EOS_Lobby_JoinLobbyById");
        ok &= LoadSym(Lobby_LeaveLobby, "EOS_Lobby_LeaveLobby");
        ok &= LoadSym(Lobby_UpdateLobbyModification, "EOS_Lobby_UpdateLobbyModification");
        ok &= LoadSym(Lobby_UpdateLobby, "EOS_Lobby_UpdateLobby");
        ok &= LoadSym(Lobby_CreateLobbySearch, "EOS_Lobby_CreateLobbySearch");
        ok &= LoadSym(Lobby_CopyLobbyDetailsHandle, "EOS_Lobby_CopyLobbyDetailsHandle");
        ok &= LoadSym(LobbyModification_AddAttribute, "EOS_LobbyModification_AddAttribute");
        ok &= LoadSym(LobbyModification_Release, "EOS_LobbyModification_Release");
        ok &= LoadSym(LobbyDetails_GetLobbyOwner, "EOS_LobbyDetails_GetLobbyOwner");
        ok &= LoadSym(LobbyDetails_CopyInfo, "EOS_LobbyDetails_CopyInfo");
        ok &= LoadSym(LobbyDetails_Info_Release, "EOS_LobbyDetails_Info_Release");
        ok &= LoadSym(LobbyDetails_CopyAttributeByKey, "EOS_LobbyDetails_CopyAttributeByKey");
        ok &= LoadSym(Lobby_Attribute_Release, "EOS_Lobby_Attribute_Release");
        ok &= LoadSym(LobbyDetails_Release, "EOS_LobbyDetails_Release");
        ok &= LoadSym(LobbySearch_SetParameter, "EOS_LobbySearch_SetParameter");
        ok &= LoadSym(LobbySearch_SetMaxResults, "EOS_LobbySearch_SetMaxResults");
        ok &= LoadSym(LobbySearch_Find, "EOS_LobbySearch_Find");
        ok &= LoadSym(LobbySearch_GetSearchResultCount, "EOS_LobbySearch_GetSearchResultCount");
        ok &= LoadSym(LobbySearch_CopySearchResultByIndex, "EOS_LobbySearch_CopySearchResultByIndex");
        ok &= LoadSym(LobbySearch_Release, "EOS_LobbySearch_Release");

        ok &= LoadSym(P2P_SendPacket, "EOS_P2P_SendPacket");
        ok &= LoadSym(P2P_GetNextReceivedPacketSize, "EOS_P2P_GetNextReceivedPacketSize");
        ok &= LoadSym(P2P_ReceivePacket, "EOS_P2P_ReceivePacket");
        ok &= LoadSym(P2P_AddNotifyPeerConnectionRequest, "EOS_P2P_AddNotifyPeerConnectionRequest");
        ok &= LoadSym(P2P_RemoveNotifyPeerConnectionRequest, "EOS_P2P_RemoveNotifyPeerConnectionRequest");
        ok &= LoadSym(P2P_AcceptConnection, "EOS_P2P_AcceptConnection");
        ok &= LoadSym(P2P_CloseConnections, "EOS_P2P_CloseConnections");

        voiceOk = true;
        voiceOk &= LoadSym(ProductUserId_ToString, "EOS_ProductUserId_ToString");
        voiceOk &= LoadSym(ProductUserId_FromString, "EOS_ProductUserId_FromString");
        voiceOk &= LoadSym(Platform_GetRTCInterface, "EOS_Platform_GetRTCInterface");
        voiceOk &= LoadSym(RTC_GetAudioInterface, "EOS_RTC_GetAudioInterface");
        voiceOk &= LoadSym(Lobby_JoinRTCRoom, "EOS_Lobby_JoinRTCRoom");
        voiceOk &= LoadSym(Lobby_LeaveRTCRoom, "EOS_Lobby_LeaveRTCRoom");
        voiceOk &= LoadSym(Lobby_GetRTCRoomName, "EOS_Lobby_GetRTCRoomName");
        voiceOk &= LoadSym(Lobby_IsRTCRoomConnected, "EOS_Lobby_IsRTCRoomConnected");
        voiceOk &= LoadSym(RTC_AddNotifyParticipantStatusChanged, "EOS_RTC_AddNotifyParticipantStatusChanged");
        voiceOk &= LoadSym(RTC_RemoveNotifyParticipantStatusChanged, "EOS_RTC_RemoveNotifyParticipantStatusChanged");
        voiceOk &= LoadSym(RTCAudio_UpdateSending, "EOS_RTCAudio_UpdateSending");
        voiceOk &= LoadSym(RTCAudio_SendAudio, "EOS_RTCAudio_SendAudio");
        voiceOk &= LoadSym(RTCAudio_AddNotifyAudioBeforeSend, "EOS_RTCAudio_AddNotifyAudioBeforeSend");
        voiceOk &= LoadSym(RTCAudio_RemoveNotifyAudioBeforeSend, "EOS_RTCAudio_RemoveNotifyAudioBeforeSend");
        voiceOk &= LoadSym(RTCAudio_AddNotifyAudioBeforeRender, "EOS_RTCAudio_AddNotifyAudioBeforeRender");
        voiceOk &= LoadSym(RTCAudio_RemoveNotifyAudioBeforeRender, "EOS_RTCAudio_RemoveNotifyAudioBeforeRender");
        voiceOk &= LoadSym(RTCAudio_AddNotifyAudioInputState, "EOS_RTCAudio_AddNotifyAudioInputState");
        voiceOk &= LoadSym(RTCAudio_RemoveNotifyAudioInputState, "EOS_RTCAudio_RemoveNotifyAudioInputState");

        if (!ok) {
            FreeLibrary(dll);
            dll = nullptr;
            return false;
        }
        loaded = true;
        return true;
    }

    void Unload() {
        if (dll) {
            FreeLibrary(dll);
            dll = nullptr;
        }
        loaded = false;
    }
};
#endif

struct PeerEndpoint {
    bool        active      = false;
    int         playerSlot  = -1;
    float       lastHeard   = 0.0f;
    sockaddr_in udpAddr{};
#ifdef HAVE_EOS_SDK
    EOS_ProductUserId eosUser = nullptr;
#endif
    bool        inMatch     = false; // Was in the lobby when the current match started
    uint32_t    dmAcked     = 0;     // Deathmatch events confirmed by this client
    uint32_t    dmSent      = 0;     // Deathmatch events sent at least once
    float       dmResend    = 0.0f;
};

} // namespace

struct NetSession::Impl {
    NetSession* owner = nullptr;

    // Winsock2 LAN UDP
    bool   wsaStarted   = false;
    SOCKET udpSock      = INVALID_SOCKET;
    SOCKET browseSock   = INVALID_SOCKET;
    bool   browseActive = false;
    sockaddr_in lanHostAddr{};
    float  hostLastHeard = 0.0f;

    // Peer table (for Host: connected clients; for Client: index 0 = host)
    PeerEndpoint peers[8]{};

    // Pending local info for hello/lobby
    char        localName[16] = "PILOTE";
    DmArchetype localVehicle  = DmArchetype::ArmoredMuscle;
    LookCode    localLook     = 0;
    bool        localReady    = false;

    // Deathmatch events: the host keeps the ordered log, the client the next expected index
    std::vector<NetDmEventPacket> dmEventLog;
    uint32_t                      dmRxNext = 0;

    void SendDmEvents(int peerIdx, uint32_t first, const NetDmEventPacket* evs, size_t count, bool reliable) {
        uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadDmEventHead) + kDmEventsPerPacket * sizeof(NetDmEventPacket)]{};
        PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmEvent };
        PayloadDmEventHead head{};
        head.matchTag   = owner->raceConfig_.matchTag;
        head.firstIndex = first;
        head.count      = static_cast<uint8_t>(count);
        std::memcpy(buf, &h, sizeof(h));
        std::memcpy(buf + sizeof(h), &head, sizeof(head));
        std::memcpy(buf + sizeof(h) + sizeof(head), evs, count * sizeof(NetDmEventPacket));
        SendRawToPeer(peerIdx, buf, sizeof(h) + sizeof(head) + count * sizeof(NetDmEventPacket), reliable);
    }

    // Sends new events at once and repeats those that are still not acknowledged
    void FlushDmEvents(float dt) {
        const uint32_t total  = static_cast<uint32_t>(dmEventLog.size());
        const float    period = (owner->backend_ == NetBackend::LanUdp) ? kDmResendLanSec : kDmResendOnlineSec;
        for (int i = 0; i < 8; ++i) {
            PeerEndpoint& p = peers[i];
            if (!p.active || !p.inMatch || p.playerSlot <= 0 || p.dmAcked >= total) continue;
            p.dmResend -= dt;
            const bool late  = (p.dmResend <= 0.0f && p.dmSent > p.dmAcked);
            const bool fresh = (p.dmSent < total && p.dmSent - p.dmAcked < 4 * kDmEventsPerPacket);
            if (!late && !fresh) continue;
            const uint32_t first = late ? p.dmAcked : p.dmSent;
            const size_t   n     = std::min<size_t>(kDmEventsPerPacket, total - first);
            SendDmEvents(i, first, &dmEventLog[first], n, true);
            p.dmSent = std::max(p.dmSent, first + static_cast<uint32_t>(n));
            if (late || p.dmResend <= 0.0f) p.dmResend = period;
        }
    }

    void ResetDmMatch() {
        dmEventLog.clear();
        dmRxNext = 0;
        for (auto& p : peers) {
            p.inMatch  = p.active && p.playerSlot > 0;
            p.dmAcked  = 0;
            p.dmSent   = 0;
            p.dmResend = 0.0f;
        }
        owner->incomingDmFires_.clear();
        owner->incomingDmEvents_.clear();
        owner->dmScoreSyncPending_ = false;
        owner->dmTrafficPending_   = false;
        owner->incomingPeds_.clear();
    }
#ifdef HAVE_EOS_SDK
    EosApi            eos{};
    bool              eosSdkInit     = false;
    EOS_HPlatform     platform       = nullptr;
    EOS_HConnect      connectHandle  = nullptr;
    EOS_HLobby        lobbyHandle    = nullptr;
    EOS_HP2P          p2pHandle      = nullptr;
    EOS_ProductUserId localUser      = nullptr;
    EOS_ProductUserId hostEosUser    = nullptr;
    EOS_NotificationId p2pConnReqId  = EOS_INVALID_NOTIFICATIONID;
    std::string       activeLobbyId;
    bool              eosDeviceIdCreated = false; // Created by this run (not found on the PC)
    bool              eosDeleteDone      = false;
    bool              eosDeleteOk        = false;
    bool              eosLoginInFlight = false;
    bool              eosLoggedIn      = false;
    bool              eosMetaDirty     = false;
    float             eosMetaDebounce  = 0.0f;
    EOS_HLobbySearch  eosActiveSearch  = nullptr;
    bool              eosSearchInFlight = false;
    bool              eosSearchQueued   = false;
    EOS_HLobbyDetails joiningLobbyDetails = nullptr;
    std::vector<std::pair<std::string, EOS_HLobbyDetails>> eosFoundLobbies;

    void ReleaseFoundEosLobbies() {
        if (eos.loaded && eos.LobbyDetails_Release) {
            for (auto& kv : eosFoundLobbies) {
                if (kv.second) eos.LobbyDetails_Release(kv.second);
            }
        }
        eosFoundLobbies.clear();
    }

    void ReleaseJoiningLobbyDetails() {
        if (joiningLobbyDetails) {
            if (eos.loaded && eos.LobbyDetails_Release) {
                eos.LobbyDetails_Release(joiningLobbyDetails);
            }
            joiningLobbyDetails = nullptr;
        }
    }

    EOS_HLobbyDetails TakeFoundEosLobbyDetails(const std::string& lobbyId) {
        for (auto it = eosFoundLobbies.begin(); it != eosFoundLobbies.end(); ++it) {
            if (it->first == lobbyId) {
                EOS_HLobbyDetails h = it->second;
                eosFoundLobbies.erase(it);
                return h;
            }
        }
        return nullptr;
    }

    void PublishEosLobbyAttributes() {
        if (!eos.loaded || !lobbyHandle || !localUser || activeLobbyId.empty()) return;
        if (owner->backend_ != NetBackend::EosP2P || owner->role_ != NetRole::Host) return;

        EOS_Lobby_UpdateLobbyModificationOptions modOpts{};
        modOpts.ApiVersion  = EOS_LOBBY_UPDATELOBBYMODIFICATION_API_LATEST;
        modOpts.LocalUserId = localUser;
        modOpts.LobbyId     = activeLobbyId.c_str();
        EOS_HLobbyModification modHandle = nullptr;
        if (eos.Lobby_UpdateLobbyModification(lobbyHandle, &modOpts, &modHandle) != EOS_EResult::EOS_Success || !modHandle) {
            return;
        }

        const char* hostNameStr = (!owner->players_.empty() && owner->players_[0].name[0])
            ? owner->players_[0].name
            : (localName[0] ? localName : "PILOTE");
        const DmArchetype hostVeh = (!owner->players_.empty()) ? owner->players_[0].vehicle : localVehicle;
        const bool inRace = (owner->state_ == NetConnState::InRace);
        std::string cfgStr = NetSession::EncodeEosLobbyConfig(owner->raceConfig_, hostVeh, inRace);

        auto addStrAttr = [&](const char* key, const char* val) {
            EOS_Lobby_AttributeData attr{};
            attr.ApiVersion   = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
            attr.Key          = key;
            attr.Value.AsUtf8 = val;
            attr.ValueType    = EOS_ELobbyAttributeType::EOS_AT_STRING;
            EOS_LobbyModification_AddAttributeOptions aOpts{};
            aOpts.ApiVersion = EOS_LOBBYMODIFICATION_ADDATTRIBUTE_API_LATEST;
            aOpts.Attribute  = &attr;
            aOpts.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
            eos.LobbyModification_AddAttribute(modHandle, &aOpts);
        };

        auto addIntAttr = [&](const char* key, int64_t val) {
            EOS_Lobby_AttributeData attr{};
            attr.ApiVersion    = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
            attr.Key           = key;
            attr.Value.AsInt64 = val;
            attr.ValueType     = EOS_ELobbyAttributeType::EOS_AT_INT64;
            EOS_LobbyModification_AddAttributeOptions aOpts{};
            aOpts.ApiVersion = EOS_LOBBYMODIFICATION_ADDATTRIBUTE_API_LATEST;
            aOpts.Attribute  = &attr;
            aOpts.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
            eos.LobbyModification_AddAttribute(modHandle, &aOpts);
        };

        addStrAttr("HOST", hostNameStr);
        addStrAttr("CFG",  cfgStr.c_str());
        addIntAttr("PROTO", static_cast<int64_t>(kProtoVer));

        EOS_Lobby_UpdateLobbyOptions updOpts{};
        updOpts.ApiVersion              = EOS_LOBBY_UPDATELOBBY_API_LATEST;
        updOpts.LobbyModificationHandle = modHandle;
        eos.Lobby_UpdateLobby(lobbyHandle, &updOpts, nullptr, &Impl::OnUpdateLobbyDone);
        eos.LobbyModification_Release(modHandle);
        eosMetaDirty    = false;
        eosMetaDebounce = 0.0f;
    }

    static void EOS_CALL OnUpdateLobbyDone(const EOS_Lobby_UpdateLobbyCallbackInfo*) {}

    void TriggerEosLobbySearch() {
        if (!browseActive || !eos.loaded || !eosLoggedIn || !lobbyHandle || !localUser) return;
        if (eosSearchInFlight) {
            eosSearchQueued = true;
            return;
        }
        EOS_Lobby_CreateLobbySearchOptions sOpts{};
        sOpts.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
        sOpts.MaxResults = 32;
        EOS_HLobbySearch searchHandle = nullptr;
        if (eos.Lobby_CreateLobbySearch(lobbyHandle, &sOpts, &searchHandle) != EOS_EResult::EOS_Success || !searchHandle) {
            return;
        }

        EOS_Lobby_AttributeData bucketParam{};
        bucketParam.ApiVersion   = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
        bucketParam.Key          = EOS_LOBBY_SEARCH_BUCKET_ID;
        bucketParam.Value.AsUtf8 = kEosLobbyBucket;
        bucketParam.ValueType    = EOS_ELobbyAttributeType::EOS_AT_STRING;

        EOS_LobbySearch_SetParameterOptions pOpts{};
        pOpts.ApiVersion   = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
        pOpts.Parameter    = &bucketParam;
        pOpts.ComparisonOp = EOS_EComparisonOp::EOS_CO_EQUAL;
        eos.LobbySearch_SetParameter(searchHandle, &pOpts);

        EOS_LobbySearch_SetMaxResultsOptions mOpts{};
        mOpts.ApiVersion = EOS_LOBBYSEARCH_SETMAXRESULTS_API_LATEST;
        mOpts.MaxResults = 32;
        eos.LobbySearch_SetMaxResults(searchHandle, &mOpts);

        eosActiveSearch   = searchHandle;
        eosSearchInFlight = true;
        eosSearchQueued   = false;

        EOS_LobbySearch_FindOptions fOpts{};
        fOpts.ApiVersion  = EOS_LOBBYSEARCH_FIND_API_LATEST;
        fOpts.LocalUserId = localUser;
        eos.LobbySearch_Find(searchHandle, &fOpts, this, &Impl::OnEosLobbySearchComplete);
    }

    static void EOS_CALL OnEosLobbySearchComplete(const EOS_LobbySearch_FindCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        EOS_HLobbySearch search = self->eosActiveSearch;
        self->eosActiveSearch   = nullptr;
        self->eosSearchInFlight = false;

        if (!search) return;

        if (data->ResultCode == EOS_EResult::EOS_Success && self->browseActive && self->eos.loaded) {
            self->ReleaseFoundEosLobbies();

            // Replace only EOS entries so parallel LAN UDP results stay untouched
            auto& list = self->owner->discoveredServers_;
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [](const NetServerEntry& e) { return e.backend == NetBackend::EosP2P; }),
                       list.end());

            EOS_LobbySearch_GetSearchResultCountOptions cntOpts{};
            cntOpts.ApiVersion = EOS_LOBBYSEARCH_GETSEARCHRESULTCOUNT_API_LATEST;
            uint32_t count = self->eos.LobbySearch_GetSearchResultCount(search, &cntOpts);
            if (count > 32u) count = 32u;

            for (uint32_t i = 0; i < count; ++i) {
                EOS_LobbySearch_CopySearchResultByIndexOptions cOpts{};
                cOpts.ApiVersion = EOS_LOBBYSEARCH_COPYSEARCHRESULTBYINDEX_API_LATEST;
                cOpts.LobbyIndex = i;
                EOS_HLobbyDetails details = nullptr;
                if (self->eos.LobbySearch_CopySearchResultByIndex(search, &cOpts, &details) != EOS_EResult::EOS_Success || !details) {
                    continue;
                }

                EOS_LobbyDetails_CopyInfoOptions infoOpts{};
                infoOpts.ApiVersion = EOS_LOBBYDETAILS_COPYINFO_API_LATEST;
                EOS_LobbyDetails_Info* info = nullptr;
                if (self->eos.LobbyDetails_CopyInfo(details, &infoOpts, &info) != EOS_EResult::EOS_Success || !info || !info->LobbyId) {
                    if (info) self->eos.LobbyDetails_Info_Release(info);
                    self->eos.LobbyDetails_Release(details);
                    continue;
                }

                // Optional protocol check (accept if PROTO absent during initial lobby creation)
                bool protoOk = true;
                {
                    EOS_LobbyDetails_CopyAttributeByKeyOptions akOpts{};
                    akOpts.ApiVersion = EOS_LOBBYDETAILS_COPYATTRIBUTEBYKEY_API_LATEST;
                    akOpts.AttrKey    = "PROTO";
                    EOS_Lobby_Attribute* attr = nullptr;
                    if (self->eos.LobbyDetails_CopyAttributeByKey(details, &akOpts, &attr) == EOS_EResult::EOS_Success && attr) {
                        if (attr->Data && attr->Data->ValueType == EOS_ELobbyAttributeType::EOS_AT_INT64) {
                            protoOk = (attr->Data->Value.AsInt64 == static_cast<int64_t>(kProtoVer));
                        }
                        self->eos.Lobby_Attribute_Release(attr);
                    }
                }
                if (!protoOk) {
                    self->eos.LobbyDetails_Info_Release(info);
                    self->eos.LobbyDetails_Release(details);
                    continue;
                }

                NetServerEntry entry{};
                entry.backend     = NetBackend::EosP2P;
                entry.address     = info->LobbyId;
                entry.port        = 0;
                const int maxP    = std::clamp(static_cast<int>(info->MaxMembers), 2, kNet.maxHumanPlayers);
                const int avail   = std::clamp(static_cast<int>(info->AvailableSlots), 0, maxP);
                entry.maxPlayers  = maxP;
                entry.playerCount = std::clamp(maxP - avail, 1, maxP);
                entry.pingMs      = 0;
                entry.lastSeenSec = self->owner->sessionClock_;
                CopyName(entry.hostName, "HOTE EN LIGNE");

                // Read HOST name attribute
                {
                    EOS_LobbyDetails_CopyAttributeByKeyOptions akOpts{};
                    akOpts.ApiVersion = EOS_LOBBYDETAILS_COPYATTRIBUTEBYKEY_API_LATEST;
                    akOpts.AttrKey    = "HOST";
                    EOS_Lobby_Attribute* attr = nullptr;
                    if (self->eos.LobbyDetails_CopyAttributeByKey(details, &akOpts, &attr) == EOS_EResult::EOS_Success && attr) {
                        if (attr->Data && attr->Data->ValueType == EOS_ELobbyAttributeType::EOS_AT_STRING &&
                            attr->Data->Value.AsUtf8 && attr->Data->Value.AsUtf8[0]) {
                            CopyName(entry.hostName, attr->Data->Value.AsUtf8);
                        }
                        self->eos.Lobby_Attribute_Release(attr);
                    }
                }

                // Read compact CFG attribute
                {
                    EOS_LobbyDetails_CopyAttributeByKeyOptions akOpts{};
                    akOpts.ApiVersion = EOS_LOBBYDETAILS_COPYATTRIBUTEBYKEY_API_LATEST;
                    akOpts.AttrKey    = "CFG";
                    EOS_Lobby_Attribute* attr = nullptr;
                    if (self->eos.LobbyDetails_CopyAttributeByKey(details, &akOpts, &attr) == EOS_EResult::EOS_Success && attr) {
                        if (attr->Data && attr->Data->ValueType == EOS_ELobbyAttributeType::EOS_AT_STRING &&
                            attr->Data->Value.AsUtf8 && attr->Data->Value.AsUtf8[0]) {
                            NetSession::DecodeEosLobbyConfig(attr->Data->Value.AsUtf8,
                                                             entry.raceConfig, entry.hostVehicle, entry.inRace);
                        }
                        self->eos.Lobby_Attribute_Release(attr);
                    }
                }

                self->eos.LobbyDetails_Info_Release(info);

                if (list.size() < 48) {
                    list.push_back(entry);
                    self->eosFoundLobbies.emplace_back(entry.address, details);
                } else {
                    self->eos.LobbyDetails_Release(details);
                }
            }

            self->owner->SortDiscoveredServers();
        }

        if (self->eos.loaded && self->eos.LobbySearch_Release) {
            self->eos.LobbySearch_Release(search);
        }

        if (self->eosSearchQueued && self->browseActive) {
            self->eosSearchQueued = false;
            self->TriggerEosLobbySearch();
        }
    }

    static EOS_P2P_SocketId MakeSocketId() {
        EOS_P2P_SocketId sid{};
        sid.ApiVersion = EOS_P2P_SOCKETID_API_LATEST;
        std::strncpy(sid.SocketName, "APEXGP_RACE", sizeof(sid.SocketName) - 1);
        return sid;
    }

    // Marker: the DeviceID present in the Windows profile was created by this copy of the game
    fs::path DeviceIdMarker() const { return fs::path(owner->savesDir_) / "eos_cache" / "device_id.txt"; }

    static void EOS_CALL OnDeleteDeviceId(const EOS_Connect_DeleteDeviceIdCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        self->eosDeleteDone = true;
        self->eosDeleteOk   = (data->ResultCode == EOS_EResult::EOS_Success || data->ResultCode == EOS_EResult::EOS_NotFound);
    }

    static void EOS_CALL OnCreateDeviceId(const EOS_Connect_CreateDeviceIdCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        if (data->ResultCode == EOS_EResult::EOS_Success) {
            self->eosDeviceIdCreated = true;
            std::ofstream marker(self->DeviceIdMarker());
            marker << "DeviceID Epic anonyme cree par ce jeu dans le profil Windows (efface a la fermeture).\n";
        }
        if (data->ResultCode == EOS_EResult::EOS_Success ||
            data->ResultCode == EOS_EResult::EOS_DuplicateNotAllowed) {
            self->BeginEosConnectLogin();
        } else {
            self->eosLoginInFlight = false;
            self->owner->state_ = NetConnState::Error;
            self->owner->statusMsg_ = std::string("EOS DeviceID: ") + self->eos.EResult_ToString(data->ResultCode);
        }
    }

    void BeginEosConnectLogin() {
        EOS_Connect_Credentials creds{};
        creds.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
        creds.Type       = EOS_EExternalCredentialType::EOS_ECT_DEVICEID_ACCESS_TOKEN;
        creds.Token      = nullptr;

        EOS_Connect_UserLoginInfo loginInfo{};
        loginInfo.ApiVersion  = EOS_CONNECT_USERLOGININFO_API_LATEST;
        loginInfo.DisplayName = localName[0] ? localName : "PILOTE";

        EOS_Connect_LoginOptions opts{};
        opts.ApiVersion    = EOS_CONNECT_LOGIN_API_LATEST;
        opts.Credentials   = &creds;
        opts.UserLoginInfo = &loginInfo;
        eos.Connect_Login(connectHandle, &opts, this, &Impl::OnConnectLogin);
    }

    static void EOS_CALL OnConnectLogin(const EOS_Connect_LoginCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        self->eosLoginInFlight = false;
        if (data->ResultCode == EOS_EResult::EOS_Success) {
            self->localUser   = data->LocalUserId;
            self->eosLoggedIn = true;
            if (self->owner->state_ == NetConnState::Initializing) {
                self->owner->state_     = NetConnState::Ready;
                self->owner->statusMsg_ = "EOS PRET (P2P + RELAIS ACTIFS)";
            }
            // Register P2P incoming connection listener
            EOS_P2P_SocketId sid = MakeSocketId();
            EOS_P2P_AddNotifyPeerConnectionRequestOptions reqOpts{};
            reqOpts.ApiVersion  = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST;
            reqOpts.LocalUserId = self->localUser;
            reqOpts.SocketId    = &sid;
            self->p2pConnReqId  = self->eos.P2P_AddNotifyPeerConnectionRequest(
                self->p2pHandle, &reqOpts, self, &Impl::OnP2PConnectionRequest);
            // If Server Browser was already opened while EOS login was finishing, trigger an online search now!
            if (self->browseActive) {
                self->TriggerEosLobbySearch();
            }
        } else {
            self->owner->state_ = NetConnState::Error;
            self->owner->statusMsg_ = std::string("EOS Login: ") + self->eos.EResult_ToString(data->ResultCode);
        }
    }

    static void EOS_CALL OnP2PConnectionRequest(const EOS_P2P_OnIncomingConnectionRequestInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self || !self->p2pHandle) return;
        if (!data->SocketId || std::strcmp(data->SocketId->SocketName, "APEXGP_RACE") != 0) return;

        EOS_P2P_AcceptConnectionOptions acc{};
        acc.ApiVersion   = EOS_P2P_ACCEPTCONNECTION_API_LATEST;
        acc.LocalUserId  = self->localUser;
        acc.RemoteUserId = data->RemoteUserId;
        acc.SocketId     = data->SocketId;
        self->eos.P2P_AcceptConnection(self->p2pHandle, &acc);
    }

    // --- Voice: one room of Epic for each lobby. Nobody enters it, and no microphone is touched, before the player agreed
    enum class Rtc { Out, Joining, In };
    EOS_HRTC           rtcHandle   = nullptr;
    EOS_HRTCAudio      rtcAudio    = nullptr;
    Rtc                rtc         = Rtc::Out;
    std::string        rtcRoom;
    float              rtcRetry    = 0.0f;
    int                rtcFails    = 0;
    bool               rtcSending  = false;
    bool               voiceRefused = false;  // Epic does not let this game create voice rooms (portal), learnt from a failure
    bool               createdWithVoice = false;
    std::atomic<int>   rtcInput{ 0 };         // EOS_ERTCAudioInputStatus
    std::atomic<EOS_ProductUserId> voiceUser[kVoiceSlots]{};
    EOS_NotificationId rtcOnStatus = EOS_INVALID_NOTIFICATIONID, rtcOnSend = EOS_INVALID_NOTIFICATIONID;
    EOS_NotificationId rtcOnRender = EOS_INVALID_NOTIFICATIONID, rtcOnInput = EOS_INVALID_NOTIFICATIONID;

    EOS_Lobby_LocalRTCOptions LocalRtcOptions() const {
        EOS_Lobby_LocalRTCOptions o{};
        o.ApiVersion = EOS_LOBBY_LOCALRTCOPTIONS_API_LATEST;
        o.bUseManualAudioInput = owner->voiceTest_ ? EOS_TRUE : EOS_FALSE;
        o.bLocalAudioDeviceInputStartsMuted = EOS_TRUE;
        return o;
    }

    void BeginCreateLobby() {
        createdWithVoice = rtcAudio && !voiceRefused;
        const EOS_Lobby_LocalRTCOptions local = LocalRtcOptions();
        EOS_Lobby_CreateLobbyOptions opts{};
        opts.ApiVersion                   = EOS_LOBBY_CREATELOBBY_API_LATEST;
        opts.LocalUserId                  = localUser;
        opts.MaxLobbyMembers              = static_cast<uint32_t>(kNet.maxHumanPlayers);
        opts.PermissionLevel              = EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED;
        opts.bPresenceEnabled             = EOS_FALSE;
        opts.bAllowInvites                = EOS_FALSE;
        opts.BucketId                     = kEosLobbyBucket;
        opts.bDisableHostMigration        = EOS_TRUE;
        opts.bEnableRTCRoom               = createdWithVoice ? EOS_TRUE : EOS_FALSE;
        opts.LocalRTCOptions              = createdWithVoice ? &local : nullptr;
        opts.RTCRoomJoinActionType        = EOS_ELobbyRTCRoomJoinActionType::EOS_LRRJAT_ManualJoin;
        opts.LobbyId                      = nullptr; // Unique EOS-generated ID (discovered via Server Browser)
        opts.bEnableJoinById              = EOS_TRUE;
        eos.Lobby_CreateLobby(lobbyHandle, &opts, this, &Impl::OnCreateLobby);
    }

    static void EOS_CALL OnVoiceStatus(const EOS_RTC_ParticipantStatusChangedCallbackInfo*) {} // The SDK asks for this listener
    static void EOS_CALL OnVoiceSending(const EOS_RTCAudio_UpdateSendingCallbackInfo*) {}
    static void EOS_CALL OnVoiceInput(const EOS_RTCAudio_AudioInputStateCallbackInfo* data) {
        static_cast<Impl*>(data->ClientData)->rtcInput = static_cast<int>(data->Status);
    }
    static void EOS_CALL OnVoiceMic(const EOS_RTCAudio_AudioBeforeSendCallbackInfo* data) { // Audio thread
        auto* self = static_cast<Impl*>(data->ClientData);
        if (data->Buffer) self->owner->voice_.FilterMic(data->Buffer->Frames, data->Buffer->FramesCount, data->Buffer->SampleRate, data->Buffer->Channels);
    }
    static void EOS_CALL OnVoiceHeard(const EOS_RTCAudio_AudioBeforeRenderCallbackInfo* data) { // Audio thread
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!data->Buffer) return;
        int slot = -1;
        for (int i = 0; i < kVoiceSlots; ++i) if (data->ParticipantId && self->voiceUser[i].load() == data->ParticipantId) slot = i;
        self->owner->voice_.FilterVoice(slot, data->Buffer->Frames, data->Buffer->FramesCount, data->Buffer->SampleRate, data->Buffer->Channels);
        if (self->owner->voiceTest_) std::fill(data->Buffer->Frames, data->Buffer->Frames + data->Buffer->FramesCount * data->Buffer->Channels, static_cast<int16_t>(0));
    }

    void StopListening() {
        if (rtcOnStatus != EOS_INVALID_NOTIFICATIONID) eos.RTC_RemoveNotifyParticipantStatusChanged(rtcHandle, rtcOnStatus);
        if (rtcOnSend   != EOS_INVALID_NOTIFICATIONID) eos.RTCAudio_RemoveNotifyAudioBeforeSend(rtcAudio, rtcOnSend);
        if (rtcOnRender != EOS_INVALID_NOTIFICATIONID) eos.RTCAudio_RemoveNotifyAudioBeforeRender(rtcAudio, rtcOnRender);
        if (rtcOnInput  != EOS_INVALID_NOTIFICATIONID) eos.RTCAudio_RemoveNotifyAudioInputState(rtcAudio, rtcOnInput);
        rtcOnStatus = rtcOnSend = rtcOnRender = rtcOnInput = EOS_INVALID_NOTIFICATIONID;
        rtcInput = 0;
    }

    // The filters must be in place before any sound goes through
    EOS_EResult StartListening() {
        char     name[256]{};
        uint32_t size = sizeof(name);
        EOS_Lobby_GetRTCRoomNameOptions nOpts{};
        nOpts.ApiVersion  = EOS_LOBBY_GETRTCROOMNAME_API_LATEST;
        nOpts.LobbyId     = activeLobbyId.c_str();
        nOpts.LocalUserId = localUser;
        const EOS_EResult named = eos.Lobby_GetRTCRoomName(lobbyHandle, &nOpts, name, &size);
        if (named != EOS_EResult::EOS_Success) return named; // EOS_Disabled: lobby made without voice
        rtcRoom = name;
        EOS_RTC_AddNotifyParticipantStatusChangedOptions sOpts{};
        sOpts.ApiVersion = EOS_RTC_ADDNOTIFYPARTICIPANTSTATUSCHANGED_API_LATEST;
        sOpts.LocalUserId = localUser; sOpts.RoomName = rtcRoom.c_str();
        rtcOnStatus = eos.RTC_AddNotifyParticipantStatusChanged(rtcHandle, &sOpts, this, &Impl::OnVoiceStatus);
        EOS_RTCAudio_AddNotifyAudioBeforeSendOptions mOpts{};
        mOpts.ApiVersion = EOS_RTCAUDIO_ADDNOTIFYAUDIOBEFORESEND_API_LATEST;
        mOpts.LocalUserId = localUser; mOpts.RoomName = rtcRoom.c_str();
        rtcOnSend = eos.RTCAudio_AddNotifyAudioBeforeSend(rtcAudio, &mOpts, this, &Impl::OnVoiceMic);
        EOS_RTCAudio_AddNotifyAudioBeforeRenderOptions rOpts{};
        rOpts.ApiVersion = EOS_RTCAUDIO_ADDNOTIFYAUDIOBEFORERENDER_API_LATEST;
        rOpts.LocalUserId = localUser; rOpts.RoomName = rtcRoom.c_str(); rOpts.bUnmixedAudio = EOS_TRUE;
        rtcOnRender = eos.RTCAudio_AddNotifyAudioBeforeRender(rtcAudio, &rOpts, this, &Impl::OnVoiceHeard);
        EOS_RTCAudio_AddNotifyAudioInputStateOptions iOpts{};
        iOpts.ApiVersion = EOS_RTCAUDIO_ADDNOTIFYAUDIOINPUTSTATE_API_LATEST;
        iOpts.LocalUserId = localUser; iOpts.RoomName = rtcRoom.c_str();
        rtcOnInput = eos.RTCAudio_AddNotifyAudioInputState(rtcAudio, &iOpts, this, &Impl::OnVoiceInput);
        if (rtcOnStatus != EOS_INVALID_NOTIFICATIONID && rtcOnSend != EOS_INVALID_NOTIFICATIONID && rtcOnRender != EOS_INVALID_NOTIFICATIONID) return EOS_EResult::EOS_Success;
        StopListening();
        return EOS_EResult::EOS_UnexpectedError;
    }

    static void EOS_CALL OnVoiceJoined(const EOS_Lobby_JoinRTCRoomCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (self->rtc != Rtc::Joining || !data->LobbyId || self->activeLobbyId != data->LobbyId) return; // Left meanwhile
        if (data->ResultCode == EOS_EResult::EOS_Success) { self->rtc = Rtc::In; self->rtcFails = 0; self->rtcSending = false; self->SetSending(false, true); return; }
        self->VoiceFailed(data->ResultCode);
    }
    static void EOS_CALL OnVoiceLeft(const EOS_Lobby_LeaveRTCRoomCallbackInfo*) {}

    void VoiceFailed(EOS_EResult code) {
        std::printf("[VOICE] salon vocal : %s\n", eos.EResult_ToString(code));
        StopListening();
        rtc      = Rtc::Out;
        rtcRetry = 4.0f * static_cast<float>(++rtcFails);
        const bool denied = code == EOS_EResult::EOS_AccessDenied || code == EOS_EResult::EOS_MissingPermissions || code == EOS_EResult::EOS_Disabled;
        if (denied) rtcFails = 99;
        owner->voiceState_ = denied ? VoiceState::NotAllowed : VoiceState::Failed;
    }

    void SetSending(bool on, bool force = false) {
        if (rtc != Rtc::In || (on == rtcSending && !force)) return;
        rtcSending = on;
        EOS_RTCAudio_UpdateSendingOptions o{};
        o.ApiVersion  = EOS_RTCAUDIO_UPDATESENDING_API_LATEST;
        o.LocalUserId = localUser;
        o.RoomName    = rtcRoom.c_str();
        o.AudioStatus = on ? EOS_ERTCAudioStatus::EOS_RTCAS_Enabled : EOS_ERTCAudioStatus::EOS_RTCAS_Disabled;
        eos.RTCAudio_UpdateSending(rtcAudio, &o, this, &Impl::OnVoiceSending);
    }

    void LeaveVoice(bool lobbyStays) {
        if (rtc != Rtc::Out && lobbyStays && !activeLobbyId.empty()) {
            SetSending(false, true);
            EOS_Lobby_LeaveRTCRoomOptions o{};
            o.ApiVersion  = EOS_LOBBY_LEAVERTCROOM_API_LATEST;
            o.LobbyId     = activeLobbyId.c_str();
            o.LocalUserId = localUser;
            eos.Lobby_LeaveRTCRoom(lobbyHandle, &o, this, &Impl::OnVoiceLeft);
        }
        if (eos.voiceOk && rtcAudio) StopListening();
        rtc = Rtc::Out;
        rtcRoom.clear();
        rtcRetry = lobbyStays ? 1.0f : 0.0f;
        rtcFails = 0;
        rtcSending = false;
        for (auto& u : voiceUser) u = nullptr;
        owner->voiceState_ = VoiceState::None;
        owner->voice_.Reset();
    }

    void TickVoice(bool wanted, float dt) {
        const bool lobby = owner->backend_ == NetBackend::EosP2P && owner->IsOnlineActive() && !activeLobbyId.empty() && owner->localSlot_ >= 0;
        if (!wanted || !lobby || !rtcAudio) {
            if (rtc != Rtc::Out) LeaveVoice(lobby);
            owner->voiceState_ = wanted && lobby ? VoiceState::Failed : VoiceState::None;
            return;
        }
        rtcRetry = std::max(0.0f, rtcRetry - dt);
        if (rtc == Rtc::In) {
            const int input = rtcInput.load();
            owner->voiceState_ = input == static_cast<int>(EOS_ERTCAudioInputStatus::EOS_RTCAIS_Failed) || input == static_cast<int>(EOS_ERTCAudioInputStatus::EOS_RTCAIS_RecordingDisconnected)
                               ? VoiceState::NoMic : VoiceState::On;
            return;
        }
        if (rtc != Rtc::Out || rtcRetry > 0.0f || rtcFails >= 5) return;
        const EOS_EResult ready = StartListening();
        if (ready != EOS_EResult::EOS_Success) { VoiceFailed(ready); return; }
        rtc = Rtc::Joining;
        owner->voiceState_ = VoiceState::Joining;
        const EOS_Lobby_LocalRTCOptions local = LocalRtcOptions();
        EOS_Lobby_JoinRTCRoomOptions o{};
        o.ApiVersion      = EOS_LOBBY_JOINRTCROOM_API_LATEST;
        o.LobbyId         = activeLobbyId.c_str();
        o.LocalUserId     = localUser;
        o.LocalRTCOptions = &local;
        eos.Lobby_JoinRTCRoom(lobbyHandle, &o, this, &Impl::OnVoiceJoined);
    }

    static void EOS_CALL OnCreateLobby(const EOS_Lobby_CreateLobbyCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        if (data->ResultCode != EOS_EResult::EOS_Success && self->createdWithVoice && self->owner->state_ == NetConnState::CreatingLobby) {
            std::printf("[VOICE] salon avec voix refuse : %s\n", self->eos.EResult_ToString(data->ResultCode));
            self->voiceRefused = true; // The game matters more than the voice: same lobby without it
            self->BeginCreateLobby();
            return;
        }
        if (data->ResultCode == EOS_EResult::EOS_Success) {
            self->activeLobbyId     = data->LobbyId ? data->LobbyId : "";
            self->owner->roomCode_  = self->activeLobbyId;
            self->owner->state_     = NetConnState::InLobby;
            self->owner->statusMsg_ = "SALON EN LIGNE PUBLIC ACTIF — VISIBLE DANS LE NAVIGATEUR";
            self->PublishEosLobbyAttributes();
        } else {
            self->owner->role_      = NetRole::None;
            self->owner->backend_   = NetBackend::None;
            self->owner->state_     = NetConnState::Error;
            self->owner->statusMsg_ = std::string("Creation salon: ") + self->eos.EResult_ToString(data->ResultCode);
        }
    }

    void HandleEosLobbyJoined(EOS_EResult resultCode, const char* lobbyId) {
        ReleaseJoiningLobbyDetails();
        if (resultCode == EOS_EResult::EOS_Success) {
            activeLobbyId = lobbyId ? lobbyId : "";
            owner->roomCode_ = activeLobbyId;

            // Resolve lobby owner (host ProductUserId)
            EOS_Lobby_CopyLobbyDetailsHandleOptions copyOpts{};
            copyOpts.ApiVersion  = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
            copyOpts.LobbyId     = activeLobbyId.c_str();
            copyOpts.LocalUserId = localUser;
            EOS_HLobbyDetails details = nullptr;
            if (eos.Lobby_CopyLobbyDetailsHandle(lobbyHandle, &copyOpts, &details) == EOS_EResult::EOS_Success && details) {
                EOS_LobbyDetails_GetLobbyOwnerOptions ownOpts{};
                ownOpts.ApiVersion = EOS_LOBBYDETAILS_GETLOBBYOWNER_API_LATEST;
                hostEosUser  = eos.LobbyDetails_GetLobbyOwner(details, &ownOpts);
                eos.LobbyDetails_Release(details);
            }

            if (hostEosUser && eos.ProductUserId_IsValid(hostEosUser)) {
                peers[0] = PeerEndpoint{};
                peers[0].active    = true;
                peers[0].eosUser   = hostEosUser;
                peers[0].lastHeard = owner->sessionClock_;
                hostLastHeard      = owner->sessionClock_;
                owner->state_      = NetConnState::InLobby;
                owner->statusMsg_  = "CONNECTE AU SALON EN LIGNE";
                owner->ClientSendHello();
            } else {
                owner->state_     = NetConnState::Error;
                owner->statusMsg_ = "Hote du salon introuvable";
            }
        } else {
            owner->role_      = NetRole::None;
            owner->backend_   = NetBackend::None;
            owner->state_     = NetConnState::Error;
            owner->statusMsg_ = std::string("Impossible de rejoindre (") + eos.EResult_ToString(resultCode) + ")";
        }
    }

    static void EOS_CALL OnJoinLobby(const EOS_Lobby_JoinLobbyCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        self->HandleEosLobbyJoined(data->ResultCode, data->LobbyId);
    }

    static void EOS_CALL OnJoinLobbyById(const EOS_Lobby_JoinLobbyByIdCallbackInfo* data) {
        auto* self = static_cast<Impl*>(data->ClientData);
        if (!self) return;
        self->HandleEosLobbyJoined(data->ResultCode, data->LobbyId);
    }

    static void EOS_CALL OnLeaveOrDestroyLobby(const EOS_Lobby_LeaveLobbyCallbackInfo*) {}
    static void EOS_CALL OnDestroyLobbyDone(const EOS_Lobby_DestroyLobbyCallbackInfo*) {}
#endif

    bool EnsureWsa() {
        if (wsaStarted) return true;
        WSADATA wd{};
        if (WSAStartup(MAKEWORD(2, 2), &wd) == 0) {
            wsaStarted = true;
            return true;
        }
        return false;
    }

    void CloseUdp() {
        if (udpSock != INVALID_SOCKET) {
            closesocket(udpSock);
            udpSock = INVALID_SOCKET;
        }
    }

    void ClearPeers() {
        for (auto& p : peers) p = PeerEndpoint{};
    }

    int FindOrAddUdpPeer(const sockaddr_in& addr, float now) {
        for (int i = 0; i < 8; ++i) {
            if (peers[i].active &&
                peers[i].udpAddr.sin_addr.s_addr == addr.sin_addr.s_addr &&
                peers[i].udpAddr.sin_port == addr.sin_port) {
                peers[i].lastHeard = now;
                return i;
            }
        }
        for (int i = 0; i < 8; ++i) {
            if (!peers[i].active) {
                peers[i] = PeerEndpoint{};
                peers[i].active    = true;
                peers[i].udpAddr   = addr;
                peers[i].lastHeard = now;
                return i;
            }
        }
        return -1;
    }

#ifdef HAVE_EOS_SDK
    int FindOrAddEosPeer(EOS_ProductUserId uid, float now) {
        for (int i = 0; i < 8; ++i) {
            if (peers[i].active && peers[i].eosUser == uid) {
                peers[i].lastHeard = now;
                return i;
            }
        }
        for (int i = 0; i < 8; ++i) {
            if (!peers[i].active) {
                peers[i] = PeerEndpoint{};
                peers[i].active    = true;
                peers[i].eosUser   = uid;
                peers[i].lastHeard = now;
                return i;
            }
        }
        return -1;
    }
#endif

    int debugLossEvery = 0;
    int debugLossCount = 0;

    void SendRawToPeer(int peerIdx, const void* data, size_t len, bool reliable) {
        (void)reliable; // LAN UDP has no reliable channel
        if (peerIdx < 0 || peerIdx >= 8 || !peers[peerIdx].active) return;
        if (debugLossEvery > 0 && ++debugLossCount % debugLossEvery == 0) return;
        if (owner->backend_ == NetBackend::LanUdp) {
            if (udpSock == INVALID_SOCKET) return;
            sendto(udpSock, reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                   reinterpret_cast<const sockaddr*>(&peers[peerIdx].udpAddr), sizeof(sockaddr_in));
        }
#ifdef HAVE_EOS_SDK
        else if (owner->backend_ == NetBackend::EosP2P) {
            if (!p2pHandle || !localUser || !peers[peerIdx].eosUser) return;
            EOS_P2P_SocketId sid = MakeSocketId();
            EOS_P2P_SendPacketOptions opts{};
            opts.ApiVersion                  = EOS_P2P_SENDPACKET_API_LATEST;
            opts.LocalUserId                 = localUser;
            opts.RemoteUserId                = peers[peerIdx].eosUser;
            opts.SocketId                    = &sid;
            opts.Channel                     = reliable ? 1 : 0;
            opts.DataLengthBytes             = static_cast<uint32_t>(len);
            opts.Data                        = data;
            opts.bAllowDelayedDelivery       = EOS_TRUE;
            opts.Reliability                 = reliable ? EOS_EPacketReliability::EOS_PR_ReliableOrdered
                                                        : EOS_EPacketReliability::EOS_PR_UnreliableUnordered;
            opts.bDisableAutoAcceptConnection = EOS_FALSE;
            eos.P2P_SendPacket(p2pHandle, &opts);
        }
#endif
    }

    void SendToHost(const void* data, size_t len, bool reliable) {
        if (owner->role_ != NetRole::Client) return;
        SendRawToPeer(0, data, len, reliable);
    }

    void BroadcastToClients(const void* data, size_t len, bool reliable) {
        if (owner->role_ != NetRole::Host) return;
        for (int i = 0; i < 8; ++i) {
            if (peers[i].active && peers[i].playerSlot > 0) {
                SendRawToPeer(i, data, len, reliable);
            }
        }
    }
};

NetSession::NetSession() {
    impl_ = new Impl();
    impl_->owner = this;
    ResetPlayers();
}

NetSession::~NetSession() {
    Shutdown();
    delete impl_;
    impl_ = nullptr;
}

void NetSession::ResetPlayers() {
    players_.assign(kNet.maxHumanPlayers, NetLobbyPlayer{});
    for (int i = 0; i < kNet.maxHumanPlayers; ++i) {
        players_[i].slot = i;
    }
}

void NetSession::LoadCredentials() {
    creds_ = NetEosCredentials{};

#ifdef EOS_CFG_PRODUCT_ID
    creds_.productId    = HIDDEN_TEXT(EOS_CFG_PRODUCT_ID);
#endif
#ifdef EOS_CFG_SANDBOX_ID
    creds_.sandboxId    = HIDDEN_TEXT(EOS_CFG_SANDBOX_ID);
#endif
#ifdef EOS_CFG_DEPLOYMENT_ID
    creds_.deploymentId = HIDDEN_TEXT(EOS_CFG_DEPLOYMENT_ID);
#endif
#ifdef EOS_CFG_CLIENT_ID
    creds_.clientId     = HIDDEN_TEXT(EOS_CFG_CLIENT_ID);
#endif
#ifdef EOS_CFG_CLIENT_SECRET
    creds_.clientSecret = HIDDEN_TEXT(EOS_CFG_CLIENT_SECRET);
#endif

    // Optional runtime override in dist/saves/eos.ini
    if (!savesDir_.empty()) {
        fs::path iniPath = fs::path(savesDir_) / "eos.ini";
        std::ifstream in(iniPath);
        if (in.is_open()) {
            std::string line;
            while (std::getline(in, line)) {
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = TrimStr(line.substr(0, eq));
                std::string v = TrimStr(line.substr(eq + 1));
                if (k.empty() || k[0] == '#') continue;
                if (k == "productId" && !v.empty())         creds_.productId = v;
                else if (k == "sandboxId" && !v.empty())    creds_.sandboxId = v;
                else if (k == "deploymentId" && !v.empty()) creds_.deploymentId = v;
                else if (k == "clientId" && !v.empty())     creds_.clientId = v;
                else if (k == "clientSecret" && !v.empty()) creds_.clientSecret = v;
            }
        }
    }
}

void NetSession::Init(const std::string& savesDir) {
    savesDir_ = savesDir;
    LoadCredentials();
    statusMsg_ = creds_.IsValid()
        ? "Pret - choisissez En ligne (EOS) ou LAN direct"
        : "EOS non configure (lancez configure_eos.cmd) - LAN direct disponible";
}

bool NetSession::IsEosDllAvailable() const {
#ifdef HAVE_EOS_SDK
    if (impl_->eos.loaded) return true;
    fs::path dllPath = fs::path(savesDir_).parent_path() / "EOSSDK-Win64-Shipping.dll";
    std::error_code ec;
    return fs::exists(dllPath, ec) || fs::exists("EOSSDK-Win64-Shipping.dll", ec);
#else
    return false;
#endif
}

bool NetSession::VoiceInputActive() const {
#ifdef HAVE_EOS_SDK
    return impl_->rtcInput.load() == static_cast<int>(EOS_ERTCAudioInputStatus::EOS_RTCAIS_Recording);
#else
    return false;
#endif
}

void NetSession::SendVoiceTest(const int16_t* samples, uint32_t frames) {
#ifdef HAVE_EOS_SDK
    if (!voiceTest_ || impl_->rtc != Impl::Rtc::In) return;
    std::vector<int16_t> copy(samples, samples + frames);
    EOS_RTCAudio_AudioBuffer b{};
    b.ApiVersion = EOS_RTCAUDIO_AUDIOBUFFER_API_LATEST;
    b.Frames = copy.data(); b.FramesCount = frames; b.SampleRate = 48000; b.Channels = 1;
    EOS_RTCAudio_SendAudioOptions o{};
    o.ApiVersion  = EOS_RTCAUDIO_SENDAUDIO_API_LATEST;
    o.LocalUserId = impl_->localUser;
    o.RoomName    = impl_->rtcRoom.c_str();
    o.Buffer      = &b;
    impl_->eos.RTCAudio_SendAudio(impl_->rtcAudio, &o);
#else
    (void)samples; (void)frames;
#endif
}

void NetSession::UpdateVoice(const Settings& s, VoiceFrame frame, float dt) {
    const bool lobby = backend_ == NetBackend::EosP2P && IsOnlineActive() && localSlot_ >= 0;
#ifdef HAVE_EOS_SDK
    impl_->TickVoice(VoiceChat::Allowed(s), dt);
    frame.connected = impl_->rtc == Impl::Rtc::In;
#else
    frame.connected = false;
#endif
    frame.localSlot = lobby ? localSlot_ : -1;
    for (int i = 0; i < kVoiceSlots; ++i) {
        if (!lobby || i >= static_cast<int>(players_.size()) || !players_[i].connected) { voiceFlags_[i] = 0; voice_.ForgetPlayer(i); }
        frame.flags[i] = voiceFlags_[i];
    }
    voice_.Update(s, frame, dt);
#ifdef HAVE_EOS_SDK
    impl_->SetSending(voice_.MicWanted());
#endif
    if (!lobby) { voiceTold_ = 0; voiceTellIn_ = 0.0f; return; }

    // At each change, and from time to time for those who arrive
    voiceTellIn_ -= dt;
    const uint8_t mine = voice_.LocalFlags();
    if (mine == voiceTold_ && voiceTellIn_ > 0.0f) return;
    voiceTold_   = mine;
    voiceTellIn_ = 1.0f;
    voiceFlags_[localSlot_] = mine;
    if (role_ == NetRole::Host) { HostBroadcastVoice(); return; }
    uint8_t buf[sizeof(PacketHeader) + 1]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgVoiceFlags };
    std::memcpy(buf, &h, sizeof(h));
    buf[sizeof(h)] = mine;
    impl_->SendToHost(buf, sizeof(buf), true);
}

void NetSession::HostBroadcastVoice() {
#ifdef HAVE_EOS_SDK
    if (role_ != NetRole::Host || backend_ != NetBackend::EosP2P || !impl_->eos.voiceOk) return;
    PayloadVoiceRoster p{};
    auto put = [&](int slot, EOS_ProductUserId user) {
        p.flags[slot] = voiceFlags_[slot];
        int32_t size = sizeof(p.user[slot]);
        if (impl_->eos.ProductUserId_ToString(user, p.user[slot], &size) != EOS_EResult::EOS_Success) p.user[slot][0] = '\0';
    };
    for (auto& u : impl_->voiceUser) u = nullptr;
    put(0, impl_->localUser);
    for (const PeerEndpoint& peer : impl_->peers) {
        if (!peer.active || peer.playerSlot <= 0 || peer.playerSlot >= kVoiceSlots) continue;
        put(peer.playerSlot, peer.eosUser);
        impl_->voiceUser[peer.playerSlot] = peer.eosUser;
    }
    uint8_t buf[sizeof(PacketHeader) + sizeof(p)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgVoiceRoster };
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &p, sizeof(p));
    impl_->BroadcastToClients(buf, sizeof(buf), true);
#endif
}

bool NetSession::IsEosLoggedIn() const {
#ifdef HAVE_EOS_SDK
    return impl_->eosLoggedIn;
#else
    return false;
#endif
}

bool NetSession::EnsureEosInitialized(const char* localDisplayName) {
#ifdef HAVE_EOS_SDK
    if (localDisplayName && localDisplayName[0]) {
        std::strncpy(impl_->localName, localDisplayName, sizeof(impl_->localName) - 1);
        impl_->localName[sizeof(impl_->localName) - 1] = '\0';
    }
    if (impl_->eosLoggedIn) return true;
    if (impl_->eosLoginInFlight) return true;

    if (!creds_.IsValid()) {
        state_     = NetConnState::Error;
        statusMsg_ = "Identifiants EOS absents : lancez configure_eos.cmd";
        return false;
    }

    fs::path dllPath = fs::path(savesDir_).parent_path() / "EOSSDK-Win64-Shipping.dll";
    if (!impl_->eos.Load(dllPath.string())) {
        state_     = NetConnState::Error;
        statusMsg_ = "EOSSDK-Win64-Shipping.dll introuvable dans dist\\";
        return false;
    }

    if (!impl_->eosSdkInit) {
        EOS_InitializeOptions initOpts{};
        initOpts.ApiVersion     = EOS_INITIALIZE_API_LATEST;
        initOpts.ProductName    = "ApexRetroGP";
        initOpts.ProductVersion = kGameVersion;
        EOS_EResult r = impl_->eos.Initialize(&initOpts);
        if (r != EOS_EResult::EOS_Success && r != EOS_EResult::EOS_AlreadyConfigured) {
            state_     = NetConnState::Error;
            statusMsg_ = std::string("EOS_Initialize: ") + impl_->eos.EResult_ToString(r);
            return false;
        }
        impl_->eosSdkInit = true;
        ++eosSdkUsers;
    }

    if (!impl_->platform) {
        fs::path cacheDir = fs::path(savesDir_) / "eos_cache";
        std::error_code ec;
        fs::create_directories(cacheDir, ec);
        std::string cacheStr = cacheDir.string();

        EOS_Platform_Options pOpts{};
        pOpts.ApiVersion                      = EOS_PLATFORM_OPTIONS_API_LATEST;
        pOpts.ProductId                       = creds_.productId.c_str();
        pOpts.SandboxId                       = creds_.sandboxId.c_str();
        pOpts.DeploymentId                    = creds_.deploymentId.c_str();
        pOpts.ClientCredentials.ClientId      = creds_.clientId.c_str();
        pOpts.ClientCredentials.ClientSecret  = creds_.clientSecret.c_str();
        pOpts.bIsServer                       = EOS_FALSE;
        pOpts.Flags                           = EOS_PF_DISABLE_OVERLAY | EOS_PF_DISABLE_SOCIAL_OVERLAY;
        pOpts.CacheDirectory                  = cacheStr.c_str();
        pOpts.TickBudgetInMilliseconds        = 4;

        // Voice: only makes it possible, no microphone is opened here
        const std::string xaudio = impl_->eos.voiceOk ? VoiceLibraryPath(fs::path(savesDir_).parent_path().string()) : "";
        EOS_Windows_RTCOptions winRtc{};
        winRtc.ApiVersion      = EOS_WINDOWS_RTCOPTIONS_API_LATEST;
        winRtc.XAudio29DllPath = xaudio.c_str();
        EOS_Platform_RTCOptions rtcOpts{};
        rtcOpts.ApiVersion              = EOS_PLATFORM_RTCOPTIONS_API_LATEST;
        rtcOpts.PlatformSpecificOptions = &winRtc;
        if (!xaudio.empty()) pOpts.RTCOptions = &rtcOpts;

        impl_->platform = impl_->eos.Platform_Create(&pOpts);
        if (!impl_->platform && pOpts.RTCOptions) { pOpts.RTCOptions = nullptr; impl_->platform = impl_->eos.Platform_Create(&pOpts); }
        if (!impl_->platform) {
            state_     = NetConnState::Error;
            statusMsg_ = "EOS_Platform_Create a echoue (verifiez vos 5 cles EOS)";
            return false;
        }
        impl_->connectHandle = impl_->eos.Platform_GetConnectInterface(impl_->platform);
        impl_->lobbyHandle   = impl_->eos.Platform_GetLobbyInterface(impl_->platform);
        impl_->p2pHandle     = impl_->eos.Platform_GetP2PInterface(impl_->platform);
        impl_->rtcHandle     = pOpts.RTCOptions ? impl_->eos.Platform_GetRTCInterface(impl_->platform) : nullptr;
        impl_->rtcAudio      = impl_->rtcHandle ? impl_->eos.RTC_GetAudioInterface(impl_->rtcHandle) : nullptr;
    }

    // Create/login anonymous DeviceID (zero Epic account needed for players)
    impl_->eosLoginInFlight = true;
    state_     = NetConnState::Initializing;
    statusMsg_ = "Connexion a Epic Online Services...";

    EOS_Connect_CreateDeviceIdOptions devOpts{};
    devOpts.ApiVersion  = EOS_CONNECT_CREATEDEVICEID_API_LATEST;
    devOpts.DeviceModel = "Windows PC";
    impl_->eos.Connect_CreateDeviceId(impl_->connectHandle, &devOpts, impl_, &Impl::OnCreateDeviceId);
    return true;
#else
    (void)localDisplayName;
    state_     = NetConnState::Error;
    statusMsg_ = "Build compile sans EOS SDK (mode LAN UDP disponible)";
    return false;
#endif
}

bool NetSession::ForgetEosDeviceId(float timeoutSec) {
#ifdef HAVE_EOS_SDK
    if (!impl_->platform || !impl_->connectHandle) return false;
    impl_->eosDeleteDone = false;
    impl_->eosDeleteOk   = false;
    EOS_Connect_DeleteDeviceIdOptions opts{};
    opts.ApiVersion = EOS_CONNECT_DELETEDEVICEID_API_LATEST;
    impl_->eos.Connect_DeleteDeviceId(impl_->connectHandle, &opts, impl_, &Impl::OnDeleteDeviceId);
    for (float t = 0.0f; t < timeoutSec && !impl_->eosDeleteDone; t += 0.01f) {
        impl_->eos.Platform_Tick(impl_->platform);
        Sleep(10);
    }
    if (impl_->eosDeleteOk) {
        std::error_code ec;
        fs::remove(impl_->DeviceIdMarker(), ec);
    }
    return impl_->eosDeleteOk;
#else
    (void)timeoutSec;
    return false;
#endif
}

bool NetSession::WasEosDeviceIdCreated() const {
#ifdef HAVE_EOS_SDK
    return impl_->eosDeviceIdCreated;
#else
    return false;
#endif
}

void NetSession::SetDebugPacketLoss(int oneOutOf) {
    impl_->debugLossEvery = oneOutOf;
}

bool NetSession::RetryEosLogin(const char* localDisplayName) {
    LoadCredentials();
#ifdef HAVE_EOS_SDK
    impl_->eosLoginInFlight = false;
    if (impl_->eosLoggedIn) {
        state_     = NetConnState::Ready;
        statusMsg_ = "EOS PRET (P2P + RELAIS ACTIFS)";
        return true;
    }
#endif
    return EnsureEosInitialized(localDisplayName);
}

void NetSession::Shutdown() {
    StopServerBrowse();
    LeaveLobby();
    impl_->CloseUdp();
    if (impl_->wsaStarted) {
        WSACleanup();
        impl_->wsaStarted = false;
    }
#ifdef HAVE_EOS_SDK
    impl_->ReleaseFoundEosLobbies();
    impl_->ReleaseJoiningLobbyDetails();
    if (impl_->eosActiveSearch) {
        if (impl_->eos.loaded && impl_->eos.LobbySearch_Release) {
            impl_->eos.LobbySearch_Release(impl_->eosActiveSearch);
        }
        impl_->eosActiveSearch   = nullptr;
        impl_->eosSearchInFlight = false;
        impl_->eosSearchQueued   = false;
    }
    if (impl_->platform) {
        // Flush pending EOS_Lobby_DestroyLobby / LeaveLobby calls cleanly before releasing the platform
        impl_->eos.Platform_Tick(impl_->platform);
        std::error_code ec;
        if (fs::exists(impl_->DeviceIdMarker(), ec)) ForgetEosDeviceId(3.0f);
    }
    if (impl_->p2pHandle && impl_->p2pConnReqId != EOS_INVALID_NOTIFICATIONID) {
        impl_->eos.P2P_RemoveNotifyPeerConnectionRequest(impl_->p2pHandle, impl_->p2pConnReqId);
        impl_->p2pConnReqId = EOS_INVALID_NOTIFICATIONID;
    }
    if (impl_->platform) {
        impl_->eos.Platform_Release(impl_->platform);
        impl_->platform  = nullptr;
        impl_->rtcHandle = nullptr;
        impl_->rtcAudio  = nullptr;
    }
    if (impl_->eosSdkInit) {
        if (--eosSdkUsers == 0) impl_->eos.Shutdown(); // Final: the last session of the process only
        impl_->eosSdkInit = false;
    }
    impl_->eos.Unload();
    impl_->eosLoggedIn = false;
#endif
}

std::string NetSession::EncodeEosLobbyConfig(const NetRaceConfig& c, DmArchetype hostVehicle, bool inRace) {
    char buf[120]{};
    std::snprintf(buf, sizeof(buf), "%d|%d|%d|%d|%d|%d|%d|%u|%d|%d|%d",
                  static_cast<int>(hostVehicle), inRace ? 1 : 0, static_cast<int>(c.difficulty),
                  static_cast<int>(c.dmFormat), c.dmTimeLimitSec, c.dmKillLimit, c.dmBotCount,
                  static_cast<unsigned>(c.dmCitySeed), static_cast<int>(c.dmAmbiance), c.dmFunctionalDamage ? 1 : 0, static_cast<int>(c.dmCity));
    return std::string(buf);
}

bool NetSession::DecodeEosLobbyConfig(const std::string& encoded, NetRaceConfig& outCfg,
                                      DmArchetype& outHostVehicle, bool& outInRace) {
    int veh = 0, inRace = 0, diff = 1, format = 2, timeLimit = 300, kills = 15, bots = 10, amb = 1, func = 1, city = 0;
    unsigned seed = 2077u;
    if (std::sscanf(encoded.c_str(), "%d|%d|%d|%d|%d|%d|%d|%u|%d|%d|%d",
                    &veh, &inRace, &diff, &format, &timeLimit, &kills, &bots, &seed, &amb, &func, &city) != 11) return false;

    NetRaceConfig c{};
    c.difficulty         = static_cast<AIDifficulty>(diff);
    c.dmFormat           = static_cast<DmWinFormat>(format);
    c.dmTimeLimitSec     = timeLimit;
    c.dmKillLimit        = kills;
    c.dmBotCount         = bots;
    c.dmCitySeed         = seed;
    c.dmCity             = static_cast<DmCity>(city);
    c.dmAmbiance         = static_cast<DmAmbiance>(amb);
    c.dmFunctionalDamage = (func != 0);
    EnforceNetRaceRules(c);

    outCfg         = c;
    outHostVehicle = ToArchetype(veh);
    outInRace      = (inRace != 0);
    return true;
}

void NetSession::SortDiscoveredServers() {
    std::sort(discoveredServers_.begin(), discoveredServers_.end(),
              [](const NetServerEntry& a, const NetServerEntry& b) {
                  if (a.inRace != b.inRace) return !a.inRace;
                  if (a.backend != b.backend) return a.backend == NetBackend::EosP2P;
                  if (a.pingMs != b.pingMs) return a.pingMs < b.pingMs;
                  return a.address < b.address;
              });
}

void NetSession::ScheduleEosLobbyMetaUpdate(bool immediate) {
#ifdef HAVE_EOS_SDK
    if (backend_ != NetBackend::EosP2P || role_ != NetRole::Host) return;
    if (impl_->activeLobbyId.empty()) return;
    if (immediate) {
        impl_->PublishEosLobbyAttributes();
    } else {
        impl_->eosMetaDirty    = true;
        impl_->eosMetaDebounce = 0.45f;
    }
#else
    (void)immediate;
#endif
}

void NetSession::SetHostRaceConfig(const Settings& s) {
    raceConfig_.difficulty         = s.difficulty;
    raceConfig_.dmFormat           = s.dmFormat;
    raceConfig_.dmTimeLimitSec     = s.dmTimeLimitSec;
    raceConfig_.dmKillLimit        = s.dmKillLimit;
    raceConfig_.dmBotCount         = s.dmBotCount;
    raceConfig_.dmCitySeed         = s.dmCitySeed;
    raceConfig_.dmCity             = s.dmCity;
    raceConfig_.dmAmbiance         = s.dmAmbiance;
    raceConfig_.dmFunctionalDamage = s.dmFunctionalDamage;
    EnforceNetRaceRules(raceConfig_);
    if (role_ == NetRole::Host && state_ == NetConnState::InLobby) {
        HostBroadcastLobbySnapshot();
        ScheduleEosLobbyMetaUpdate(false);
    }
}

void NetSession::SetLocalLobbyState(bool ready, DmArchetype vehicle, LookCode look, const char* name) {
    impl_->localReady   = ready;
    impl_->localVehicle = vehicle;
    impl_->localLook    = look;
    if (name && name[0]) {
        std::strncpy(impl_->localName, name, sizeof(impl_->localName) - 1);
        impl_->localName[sizeof(impl_->localName) - 1] = '\0';
    }
    if (localSlot_ >= 0 && localSlot_ < kNet.maxHumanPlayers) {
        auto& p = players_[localSlot_];
        p.ready       = ready;
        p.vehicle     = vehicle;
        p.look = look;
        std::strncpy(p.name, impl_->localName, sizeof(p.name) - 1);
        p.name[sizeof(p.name) - 1] = '\0';
    }
    if (role_ == NetRole::Host && state_ == NetConnState::InLobby) {
        HostBroadcastLobbySnapshot();
        ScheduleEosLobbyMetaUpdate(false);
    } else if (role_ == NetRole::Client && state_ == NetConnState::InLobby) {
        ClientSendLobbyUpdate();
    }
}

bool NetSession::CreateOnlineLobby(const Settings& hostSettings) {
#ifdef HAVE_EOS_SDK
    StopServerBrowse();
    LeaveLobby();
    if (!EnsureEosInitialized(hostSettings.playerName) || !impl_->eosLoggedIn) {
        statusMsg_ = impl_->eosLoginInFlight
            ? "Connexion EOS en cours... reessayez dans 1 seconde"
            : statusMsg_;
        return false;
    }

    backend_   = NetBackend::EosP2P;
    role_      = NetRole::Host;
    state_     = NetConnState::CreatingLobby;
    localSlot_ = 0;
    roomCode_.clear();
    ResetPlayers();
    SetHostRaceConfig(hostSettings);

    auto& hp = players_[0];
    hp.slot        = 0;
    hp.connected   = true;
    hp.isHost      = true;
    hp.ready       = true;
    hp.vehicle     = hostSettings.dmVehicleArchetype;
    hp.look = hostSettings.FullLook();
    CopyName(hp.name, hostSettings.playerName);
    impl_->localVehicle = hp.vehicle;
    impl_->localReady   = true;
    CopyName(impl_->localName, hostSettings.playerName);

    statusMsg_ = "Creation du salon en ligne...";
    impl_->BeginCreateLobby();
    return true;
#else
    (void)hostSettings;
    statusMsg_ = "EOS SDK non disponible dans ce build";
    return false;
#endif
}

bool NetSession::JoinOnlineLobby(const std::string& lobbyId, const Settings& localSettings) {
#ifdef HAVE_EOS_SDK
    std::string targetId = TrimStr(lobbyId);
    if (targetId.empty()) {
        statusMsg_ = "Salon introuvable";
        return false;
    }

    // Grab cached EOS_HLobbyDetails from Server Browser before stopping browse / leaving previous lobby
    EOS_HLobbyDetails cachedDetails = impl_->TakeFoundEosLobbyDetails(targetId);
    StopServerBrowse();
    LeaveLobby();

    if (!EnsureEosInitialized(localSettings.playerName) || !impl_->eosLoggedIn) {
        if (cachedDetails && impl_->eos.loaded && impl_->eos.LobbyDetails_Release) {
            impl_->eos.LobbyDetails_Release(cachedDetails);
        }
        statusMsg_ = impl_->eosLoginInFlight
            ? "Connexion EOS en cours... reessayez dans 1 seconde"
            : statusMsg_;
        return false;
    }

    backend_   = NetBackend::EosP2P;
    role_      = NetRole::Client;
    state_     = NetConnState::JoiningLobby;
    localSlot_ = -1;
    roomCode_  = targetId;
    ResetPlayers();
    impl_->localVehicle = localSettings.dmVehicleArchetype;
    impl_->localLook    = localSettings.FullLook();
    impl_->localReady   = false;
    CopyName(impl_->localName, localSettings.playerName);

    statusMsg_ = "Connexion au salon en ligne...";
    const EOS_Lobby_LocalRTCOptions rtcLocal = impl_->LocalRtcOptions(); // Microphone closed until the player agrees
    if (cachedDetails) {
        impl_->joiningLobbyDetails = cachedDetails;
        EOS_Lobby_JoinLobbyOptions opts{};
        opts.ApiVersion         = EOS_LOBBY_JOINLOBBY_API_LATEST;
        opts.LobbyDetailsHandle = cachedDetails;
        opts.LocalUserId        = impl_->localUser;
        opts.bPresenceEnabled   = EOS_FALSE;
        opts.LocalRTCOptions       = &rtcLocal;
        opts.RTCRoomJoinActionType = EOS_ELobbyRTCRoomJoinActionType::EOS_LRRJAT_ManualJoin;
        impl_->eos.Lobby_JoinLobby(impl_->lobbyHandle, &opts, impl_, &Impl::OnJoinLobby);
    } else {
        EOS_Lobby_JoinLobbyByIdOptions opts{};
        opts.ApiVersion       = EOS_LOBBY_JOINLOBBYBYID_API_LATEST;
        opts.LobbyId          = targetId.c_str();
        opts.LocalUserId      = impl_->localUser;
        opts.bPresenceEnabled = EOS_FALSE;
        opts.LocalRTCOptions       = &rtcLocal;
        opts.RTCRoomJoinActionType = EOS_ELobbyRTCRoomJoinActionType::EOS_LRRJAT_ManualJoin;
        impl_->eos.Lobby_JoinLobbyById(impl_->lobbyHandle, &opts, impl_, &Impl::OnJoinLobbyById);
    }
    return true;
#else
    (void)lobbyId; (void)localSettings;
    statusMsg_ = "EOS SDK non disponible dans ce build";
    return false;
#endif
}

bool NetSession::CreateLanLobby(const Settings& hostSettings, uint16_t port) {
    LeaveLobby();
    if (!impl_->EnsureWsa()) {
        state_     = NetConnState::Error;
        statusMsg_ = "WSAStartup a echoue";
        return false;
    }
    uint16_t usePort = (port == 0) ? kNet.lanDefaultPort : port;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        state_     = NetConnState::Error;
        statusMsg_ = "Impossible de creer le socket UDP";
        return false;
    }
    u_long nonBlock = 1;
    ioctlsocket(s, FIONBIO, &nonBlock);

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(usePort);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        state_     = NetConnState::Error;
        statusMsg_ = "Port UDP " + std::to_string(usePort) + " deja utilise";
        return false;
    }

    impl_->udpSock = s;
    backend_       = NetBackend::LanUdp;
    role_          = NetRole::Host;
    state_         = NetConnState::InLobby;
    localSlot_     = 0;
    roomCode_      = "LAN:" + std::to_string(usePort);
    ResetPlayers();
    SetHostRaceConfig(hostSettings);

    auto& hp = players_[0];
    hp.slot        = 0;
    hp.connected   = true;
    hp.isHost      = true;
    hp.ready       = true;
    hp.vehicle     = hostSettings.dmVehicleArchetype;
    hp.look = hostSettings.FullLook();
    CopyName(hp.name, hostSettings.playerName);
    impl_->localVehicle = hostSettings.dmVehicleArchetype;
    impl_->localReady   = true;
    CopyName(impl_->localName, hostSettings.playerName);

    statusMsg_ = "SALON LAN ACTIF (PORT UDP " + std::to_string(usePort) + ")";
    return true;
}

bool NetSession::JoinLanLobby(const std::string& hostIp, const Settings& localSettings, uint16_t port) {
    LeaveLobby();
    if (!impl_->EnsureWsa()) {
        state_     = NetConnState::Error;
        statusMsg_ = "WSAStartup a echoue";
        return false;
    }
    uint16_t usePort = (port == 0) ? kNet.lanDefaultPort : port;
    std::string ip = TrimStr(hostIp);
    if (ip.empty()) ip = "127.0.0.1";

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        state_     = NetConnState::Error;
        statusMsg_ = "Impossible de creer le socket UDP";
        return false;
    }
    u_long nonBlock = 1;
    ioctlsocket(s, FIONBIO, &nonBlock);

    sockaddr_in hostAddr{};
    hostAddr.sin_family = AF_INET;
    hostAddr.sin_port   = htons(usePort);
    if (inet_pton(AF_INET, ip.c_str(), &hostAddr.sin_addr) != 1) {
        closesocket(s);
        state_     = NetConnState::Error;
        statusMsg_ = "Adresse IP invalide : " + ip;
        return false;
    }

    impl_->udpSock       = s;
    impl_->lanHostAddr   = hostAddr;
    impl_->peers[0]      = PeerEndpoint{};
    impl_->peers[0].active    = true;
    impl_->peers[0].udpAddr   = hostAddr;
    impl_->peers[0].lastHeard = sessionClock_;
    impl_->hostLastHeard      = sessionClock_;

    backend_   = NetBackend::LanUdp;
    role_      = NetRole::Client;
    state_     = NetConnState::InLobby;
    localSlot_ = -1;
    roomCode_  = ip + ":" + std::to_string(usePort);
    ResetPlayers();
    impl_->localVehicle = localSettings.dmVehicleArchetype;
    impl_->localLook    = localSettings.FullLook();
    impl_->localReady   = false;
    CopyName(impl_->localName, localSettings.playerName);

    ClientSendHello();
    statusMsg_ = "Connexion LAN vers " + roomCode_ + "...";
    return true;
}

void NetSession::LeaveLobby() {
    if (role_ == NetRole::Client && (state_ == NetConnState::InLobby || state_ == NetConnState::InRace)) {
        PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgLeave };
        impl_->SendToHost(&h, sizeof(h), true);
    } else if (role_ == NetRole::Host && (state_ == NetConnState::InLobby || state_ == NetConnState::InRace)) {
        PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgLeave };
        for (int i = 0; i < 8; ++i) {
            if (impl_->peers[i].active) {
                impl_->SendRawToPeer(i, &h, sizeof(h), true);
            }
        }
    }

#ifdef HAVE_EOS_SDK
    impl_->ReleaseJoiningLobbyDetails();
    impl_->LeaveVoice(false);
    impl_->eosMetaDirty    = false;
    impl_->eosMetaDebounce = 0.0f;
    if (backend_ == NetBackend::EosP2P && impl_->lobbyHandle && impl_->localUser && !impl_->activeLobbyId.empty()) {
        if (role_ == NetRole::Host) {
            EOS_Lobby_DestroyLobbyOptions dOpts{};
            dOpts.ApiVersion  = EOS_LOBBY_DESTROYLOBBY_API_LATEST;
            dOpts.LocalUserId = impl_->localUser;
            dOpts.LobbyId     = impl_->activeLobbyId.c_str();
            impl_->eos.Lobby_DestroyLobby(impl_->lobbyHandle, &dOpts, nullptr, &Impl::OnDestroyLobbyDone);
        } else {
            EOS_Lobby_LeaveLobbyOptions lOpts{};
            lOpts.ApiVersion  = EOS_LOBBY_LEAVELOBBY_API_LATEST;
            lOpts.LocalUserId = impl_->localUser;
            lOpts.LobbyId     = impl_->activeLobbyId.c_str();
            impl_->eos.Lobby_LeaveLobby(impl_->lobbyHandle, &lOpts, nullptr, &Impl::OnLeaveOrDestroyLobby);
        }
        impl_->activeLobbyId.clear();
    }
    if (backend_ == NetBackend::EosP2P && impl_->p2pHandle && impl_->localUser) {
        EOS_P2P_SocketId sid = Impl::MakeSocketId();
        EOS_P2P_CloseConnectionsOptions cOpts{};
        cOpts.ApiVersion  = EOS_P2P_CLOSECONNECTIONS_API_LATEST;
        cOpts.LocalUserId = impl_->localUser;
        cOpts.SocketId    = &sid;
        impl_->eos.P2P_CloseConnections(impl_->p2pHandle, &cOpts);
    }
    impl_->hostEosUser = nullptr;
#endif

    impl_->CloseUdp();
    impl_->ClearPeers();
    impl_->ResetDmMatch();
    backend_     = NetBackend::None;
    role_        = NetRole::None;
    localSlot_   = 0;
    localPingMs_ = 0;
    roomCode_.clear();
    ResetPlayers();
    incomingCarPackets_.clear();
    chatFeed_.clear();
    quickChatCooldown_    = 0.0f;
    raceStartedPending_   = false;
    returnToLobbyPending_ = false;
    state_ = IsEosLoggedIn() ? NetConnState::Ready : NetConnState::Offline;
}

void NetSession::ClientSendHello() {
    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadHello)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgHello };
    PayloadHello p{};
    p.vehicle = static_cast<uint8_t>(impl_->localVehicle);
    p.look  = static_cast<uint64_t>(impl_->localLook);
    CopyName(p.name, impl_->localName);
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &p, sizeof(p));
    impl_->SendToHost(buf, sizeof(buf), true);
}

void NetSession::ClientSendLobbyUpdate() {
    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadClientUpdate)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgClientUpdate };
    PayloadClientUpdate p{};
    p.ready   = impl_->localReady ? 1 : 0;
    p.vehicle = static_cast<uint8_t>(impl_->localVehicle);
    p.look  = static_cast<uint64_t>(impl_->localLook);
    CopyName(p.name, impl_->localName);
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &p, sizeof(p));
    impl_->SendToHost(buf, sizeof(buf), true);
}

void NetSession::HostBroadcastLobbySnapshot() {
    if (role_ != NetRole::Host) return;
    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadLobbySnapshot)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgLobbySnapshot };
    PayloadLobbySnapshot snap{};
    snap.inRace      = (state_ == NetConnState::InRace) ? 1 : 0;
    snap.playerCount = static_cast<uint8_t>(kNet.maxHumanPlayers);
    snap.cfg         = PackRaceConfig(raceConfig_);
    for (int i = 0; i < kNet.maxHumanPlayers; ++i) {
        const auto& src = players_[i];
        auto& dst       = snap.players[i];
        dst.slot        = static_cast<int8_t>(src.slot);
        dst.connected   = src.connected ? 1 : 0;
        dst.isHost      = src.isHost ? 1 : 0;
        dst.ready       = src.ready ? 1 : 0;
        dst.vehicle     = static_cast<uint8_t>(src.vehicle);
        dst.look      = static_cast<uint64_t>(src.look);
        dst.pingMs      = static_cast<uint16_t>(std::clamp(src.pingMs, 0, 9999));
        std::strncpy(dst.name, src.name, sizeof(dst.name) - 1);
    }

    for (int i = 0; i < 8; ++i) {
        if (!impl_->peers[i].active || impl_->peers[i].playerSlot <= 0) continue;
        snap.assignedSlot = static_cast<uint8_t>(impl_->peers[i].playerSlot);
        std::memcpy(buf, &h, sizeof(h));
        std::memcpy(buf + sizeof(h), &snap, sizeof(snap));
        impl_->SendRawToPeer(i, buf, sizeof(buf), true);
    }
}

bool NetSession::HostStartRace(uint32_t matchTag) {
    if (role_ != NetRole::Host || state_ != NetConnState::InLobby) return false;
    raceConfig_.matchTag = matchTag;
    state_ = NetConnState::InRace;
    impl_->ResetDmMatch();

    // Broadcast latest lobby roster first so everyone has identical player list
    HostBroadcastLobbySnapshot();
    ScheduleEosLobbyMetaUpdate(true);

    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadStartRace)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgStartRace };
    PayloadStartRace p{};
    p.cfg = PackRaceConfig(raceConfig_);
    for (int i = 0; i < 8; ++i) {
        if (!impl_->peers[i].active || impl_->peers[i].playerSlot <= 0) continue;
        p.assignedSlot = static_cast<uint8_t>(impl_->peers[i].playerSlot);
        std::memcpy(buf, &h, sizeof(h));
        std::memcpy(buf + sizeof(h), &p, sizeof(p));
        impl_->SendRawToPeer(i, buf, sizeof(buf), true);
    }
    return true;
}

void NetSession::HostReturnToLobby() {
    if (role_ != NetRole::Host) return;
    state_ = NetConnState::InLobby;
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgReturnToLobby };
    impl_->BroadcastToClients(&h, sizeof(h), true);
    HostBroadcastLobbySnapshot();
    ScheduleEosLobbyMetaUpdate(true);
}

void NetSession::SendLocalCarState(const NetCarPacket& pkt) {
    if (state_ != NetConnState::InRace) return;
    NetCarPacket copy = pkt;
    copy.seq = ++localSeq_;
    uint8_t buf[sizeof(PacketHeader) + 1 + sizeof(NetCarPacket)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgCarStateBatch };
    uint8_t count = 1;
    std::memcpy(buf, &h, sizeof(h));
    buf[sizeof(h)] = count;
    std::memcpy(buf + sizeof(h) + 1, &copy, sizeof(copy));

    if (role_ == NetRole::Client) {
        impl_->SendToHost(buf, sizeof(buf), false);
    } else if (role_ == NetRole::Host) {
        impl_->BroadcastToClients(buf, sizeof(buf), false);
    }
}

void NetSession::HostBroadcastCarStates(const std::vector<NetCarPacket>& pkts) {
    if (role_ != NetRole::Host || state_ != NetConnState::InRace || pkts.empty()) return;
    // Split into chunks <= 1100 bytes (EOS_P2P_MAX_PACKET_SIZE = 1170)
    constexpr size_t kMaxPerPacket = (1100 - sizeof(PacketHeader) - 1) / sizeof(NetCarPacket);
    size_t idx = 0;
    while (idx < pkts.size()) {
        size_t n = std::min(kMaxPerPacket, pkts.size() - idx);
        uint8_t buf[1152]{};
        PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgCarStateBatch };
        std::memcpy(buf, &h, sizeof(h));
        buf[sizeof(h)] = static_cast<uint8_t>(n);
        std::memcpy(buf + sizeof(h) + 1, &pkts[idx], n * sizeof(NetCarPacket));
        impl_->BroadcastToClients(buf, sizeof(h) + 1 + n * sizeof(NetCarPacket), false);
        idx += n;
    }
}

// ----------------------------------------------------------------------------
// Deathmatch Cyberpunk messages (host-authoritative)
// ----------------------------------------------------------------------------

void NetSession::SendDmFire(const NetDmFirePacket& pkt) {
    if (state_ != NetConnState::InRace) return;
    uint8_t buf[sizeof(PacketHeader) + sizeof(NetDmFirePacket)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmFire };
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &pkt, sizeof(pkt));
    const bool reliable = (pkt.weaponKind != 0); // Gatling rounds are too frequent to be worth a resend
    if (role_ == NetRole::Host) impl_->BroadcastToClients(buf, sizeof(buf), reliable);
    else                        impl_->SendToHost(buf, sizeof(buf), reliable);
}

void NetSession::HostBroadcastDmEvent(const NetDmEventPacket& ev) {
    if (role_ != NetRole::Host || state_ != NetConnState::InRace) return;
    if (ev.kind == static_cast<uint8_t>(DmNetEventKind::HitConfirm)) {
        // Health is also carried by the car states and score sync: a lost confirmation is harmless
        for (int i = 0; i < 8; ++i) {
            if (impl_->peers[i].active && impl_->peers[i].inMatch) {
                impl_->SendDmEvents(i, kDmUnreliableIndex, &ev, 1, false);
            }
        }
        return;
    }
    impl_->dmEventLog.push_back(ev); // Sent by FlushDmEvents() at the next Update()
}

void NetSession::HostBroadcastDmScoreSync(const NetDmScoreSyncPacket& sync) {
    if (role_ != NetRole::Host || state_ != NetConnState::InRace) return;
    uint8_t buf[sizeof(PacketHeader) + sizeof(NetDmScoreSyncPacket)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmScoreSync };
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &sync, sizeof(sync));
    impl_->BroadcastToClients(buf, sizeof(buf), false);
}

void NetSession::HostBroadcastDmTraffic(const NetDmTrafficPacket& pkt) {
    if (role_ != NetRole::Host || state_ != NetConnState::InRace) return;
    uint8_t buf[sizeof(PacketHeader) + sizeof(NetDmTrafficPacket)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmTraffic };
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &pkt, sizeof(pkt));
    impl_->BroadcastToClients(buf, sizeof(buf), false);
}

void NetSession::HostBroadcastDmPeds(const NetDmPedPacket& pkt) {
    if (role_ != NetRole::Host || state_ != NetConnState::InRace || pkt.count == 0) return;
    uint8_t buf[sizeof(PacketHeader) + sizeof(NetDmPedPacket)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmPeds };
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &pkt, sizeof(pkt));
    impl_->BroadcastToClients(buf, sizeof(buf), false);
}

void NetSession::ConsumeDmPeds(std::vector<NetDmPedPacket>& outPackets) {
    outPackets.swap(incomingPeds_);
    incomingPeds_.clear();
}

void NetSession::ConsumeDmFirePackets(std::vector<NetDmFirePacket>& outPackets) {
    outPackets.swap(incomingDmFires_);
    incomingDmFires_.clear();
}

void NetSession::ConsumeDmEventPackets(std::vector<NetDmEventPacket>& outEvents) {
    outEvents.swap(incomingDmEvents_);
    incomingDmEvents_.clear();
}

bool NetSession::ConsumeDmScoreSync(NetDmScoreSyncPacket& outSync) {
    if (!dmScoreSyncPending_) return false;
    dmScoreSyncPending_ = false;
    outSync = latestDmScoreSync_;
    return true;
}

bool NetSession::ConsumeDmTraffic(NetDmTrafficPacket& outPkt) {
    if (!dmTrafficPending_) return false;
    dmTrafficPending_ = false;
    outPkt = latestDmTraffic_;
    return true;
}

const char* NetSession::QuickChatText(uint8_t msgId) {
    switch (msgId) {
        case 0:  return "Bien joue !";
        case 1:  return "Pardon !";
        case 2:  return "Pret !";
        case 3:  return "Revanche !";
        default: return "Bien joue !";
    }
}

void NetSession::PushChatMessage(int senderSlot, uint8_t msgId, const char* senderName) {
    NetChatMessage m{};
    m.senderSlot = senderSlot;
    m.msgId      = (msgId < 4u) ? msgId : 0u;
    m.timer      = kNet.quickChatDuration;
    if (senderName && senderName[0]) {
        CopyName(m.senderName, senderName);
    } else if (senderSlot >= 0 && senderSlot < static_cast<int>(players_.size()) && players_[senderSlot].name[0]) {
        CopyName(m.senderName, players_[senderSlot].name);
    } else {
        std::snprintf(m.senderName, sizeof(m.senderName), "PILOTE %d", std::max(1, senderSlot + 1));
    }
    chatFeed_.push_back(m);
    if (chatFeed_.size() > 4) {
        chatFeed_.erase(chatFeed_.begin());
    }
}

bool NetSession::SendQuickChat(uint8_t msgId, const char* senderName) {
    if (!IsOnlineActive() || msgId >= 4u) return false;
    if (quickChatCooldown_ > 0.0f) return false;
    quickChatCooldown_ = kNet.quickChatCooldown;

    const int mySlot = std::max(0, localSlot_);
    const char* nameToUse = (senderName && senderName[0]) ? senderName : impl_->localName;
    PushChatMessage(mySlot, msgId, nameToUse);

    uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadQuickChat)]{};
    PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgQuickChat };
    PayloadQuickChat p{};
    p.senderSlot = static_cast<uint8_t>(mySlot);
    p.msgId      = msgId;
    CopyName(p.senderName, nameToUse);
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &p, sizeof(p));

    if (role_ == NetRole::Host) {
        impl_->BroadcastToClients(buf, sizeof(buf), true);
    } else if (role_ == NetRole::Client) {
        impl_->SendToHost(buf, sizeof(buf), true);
    }
    return true;
}

void NetSession::HandleIncomingPacket(int peerIdx, const uint8_t* data, size_t len) {
    if (len < sizeof(PacketHeader)) return;
    PacketHeader h{};
    std::memcpy(&h, data, sizeof(h));
    if (h.magic0 != kProtoMagic0 || h.magic1 != kProtoMagic1 || h.version != kProtoVer) return;
    const uint8_t* body = data + sizeof(h);
    const size_t   blen = len - sizeof(h);

    switch (h.type) {
        case MsgHello: {
            if (role_ != NetRole::Host || blen < sizeof(PayloadHello) || peerIdx < 0) break;
            PayloadHello p{};
            std::memcpy(&p, body, sizeof(p));

            int slot = impl_->peers[peerIdx].playerSlot;
            if (slot <= 0) {
                // Allocate first free human slot (1..maxHumanPlayers-1)
                for (int s = 1; s < kNet.maxHumanPlayers; ++s) {
                    if (!players_[s].connected) {
                        slot = s;
                        break;
                    }
                }
            }
            if (slot > 0) {
                impl_->peers[peerIdx].playerSlot = slot;
                auto& lp = players_[slot];
                lp.slot        = slot;
                lp.connected   = true;
                lp.isHost      = false;
                lp.ready       = false;
                lp.vehicle     = ToArchetype(p.vehicle);
                lp.look = NetLook(p.look, slot);
                std::strncpy(lp.name, p.name, sizeof(lp.name) - 1);
                lp.name[sizeof(lp.name) - 1] = '\0';
                if (lp.name[0] == '\0') std::snprintf(lp.name, sizeof(lp.name), "PILOTE %d", slot + 1);
                HostBroadcastLobbySnapshot();
            }
            break;
        }
        case MsgClientUpdate: {
            if (role_ != NetRole::Host || blen < sizeof(PayloadClientUpdate) || peerIdx < 0) break;
            int slot = impl_->peers[peerIdx].playerSlot;
            if (slot <= 0 || slot >= kNet.maxHumanPlayers) break;
            PayloadClientUpdate p{};
            std::memcpy(&p, body, sizeof(p));
            auto& lp       = players_[slot];
            lp.ready       = (p.ready != 0);
            lp.vehicle     = ToArchetype(p.vehicle);
            lp.look = NetLook(p.look, slot);
            if (p.name[0]) {
                std::strncpy(lp.name, p.name, sizeof(lp.name) - 1);
                lp.name[sizeof(lp.name) - 1] = '\0';
            }
            HostBroadcastLobbySnapshot();
            break;
        }
        case MsgLobbySnapshot: {
            if (role_ != NetRole::Client || blen < sizeof(PayloadLobbySnapshot)) break;
            PayloadLobbySnapshot snap{};
            std::memcpy(&snap, body, sizeof(snap));
            localSlot_  = std::clamp(static_cast<int>(snap.assignedSlot), 0, kNet.maxHumanPlayers - 1);
            raceConfig_ = UnpackRaceConfig(snap.cfg);
            for (int i = 0; i < kNet.maxHumanPlayers; ++i) {
                const auto& src = snap.players[i];
                auto& dst       = players_[i];
                dst.slot        = i;
                dst.connected   = (src.connected != 0);
                dst.isHost      = (src.isHost != 0);
                dst.ready       = (src.ready != 0);
                dst.vehicle     = ToArchetype(src.vehicle);
                dst.look = CleanLook(static_cast<LookCode>(src.look & static_cast<uint64_t>(kLookMask)));
                dst.pingMs      = src.pingMs;
                std::strncpy(dst.name, src.name, sizeof(dst.name) - 1);
                dst.name[sizeof(dst.name) - 1] = '\0';
            }
            if (state_ == NetConnState::InLobby) {
                statusMsg_ = "CONNECTE AU SALON (" + std::to_string(GetConnectedCount()) + " JOUEURS)";
            }
            break;
        }
        case MsgStartRace: {
            if (role_ != NetRole::Client || blen < sizeof(PayloadStartRace)) break;
            PayloadStartRace p{};
            std::memcpy(&p, body, sizeof(p));
            localSlot_          = std::clamp(static_cast<int>(p.assignedSlot), 0, kNet.maxHumanPlayers - 1);
            raceConfig_         = UnpackRaceConfig(p.cfg);
            state_              = NetConnState::InRace;
            impl_->ResetDmMatch();
            raceStartedPending_ = true;
            break;
        }
        case MsgCarStateBatch: {
            if (blen < 1) break;
            uint8_t count = body[0];
            if (count > 32u || blen < 1 + static_cast<size_t>(count) * sizeof(NetCarPacket)) break;
            constexpr size_t kMaxQueuedCarPackets = 256;
            for (uint8_t i = 0; i < count; ++i) {
                NetCarPacket cp{};
                std::memcpy(&cp, body + 1 + i * sizeof(NetCarPacket), sizeof(cp));
                if (!IsValidNetCarPacket(cp)) continue;
                // On host, only accept car packets matching the sender's assigned human slot
                if (role_ == NetRole::Host) {
                    if (peerIdx < 0 || impl_->peers[peerIdx].playerSlot <= 0 ||
                        static_cast<int>(cp.carId) != impl_->peers[peerIdx].playerSlot) {
                        continue;
                    }
                }
                if (incomingCarPackets_.size() < kMaxQueuedCarPackets) {
                    incomingCarPackets_.push_back(cp);
                }
            }
            break;
        }
        case MsgReturnToLobby: {
            if (role_ != NetRole::Client) break;
            state_                = NetConnState::InLobby;
            returnToLobbyPending_ = true;
            break;
        }
        case MsgPing: {
            if (blen < sizeof(PayloadPing) || peerIdx < 0) break;
            uint8_t out[sizeof(PacketHeader) + sizeof(PayloadPing)]{};
            PacketHeader rh{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgPong };
            std::memcpy(out, &rh, sizeof(rh));
            std::memcpy(out + sizeof(rh), body, sizeof(PayloadPing));
            impl_->SendRawToPeer(peerIdx, out, sizeof(out), false);
            break;
        }
        case MsgPong: {
            if (blen < sizeof(PayloadPing)) break;
            PayloadPing p{};
            std::memcpy(&p, body, sizeof(p));
            if (!std::isfinite(p.sentClock)) break;
            int rttMs = std::clamp(static_cast<int>(std::max(0.0f, (sessionClock_ - p.sentClock) * 1000.0f)), 0, 9999);
            if (role_ == NetRole::Client) {
                localPingMs_ = rttMs;
            } else if (role_ == NetRole::Host && peerIdx >= 0) {
                int slot = impl_->peers[peerIdx].playerSlot;
                if (slot > 0 && slot < kNet.maxHumanPlayers) {
                    players_[slot].pingMs = rttMs;
                }
            }
            break;
        }
        case MsgLeave: {
            if (role_ == NetRole::Host && peerIdx >= 0) {
                int slot = impl_->peers[peerIdx].playerSlot;
                if (slot > 0 && slot < kNet.maxHumanPlayers) {
                    players_[slot] = NetLobbyPlayer{};
                    players_[slot].slot = slot;
                }
                impl_->peers[peerIdx] = PeerEndpoint{};
                HostBroadcastLobbySnapshot();
            } else if (role_ == NetRole::Client) {
                disconnectReason_    = "L'hote a ferme le salon.";
                disconnectedPending_ = true;
                LeaveLobby();
            }
            break;
        }
        case MsgQuickChat: {
            if (blen < sizeof(PayloadQuickChat)) break;
            PayloadQuickChat p{};
            std::memcpy(&p, body, sizeof(p));
            p.senderName[sizeof(p.senderName) - 1] = '\0';
            if (p.msgId >= 4u) break;
            int slot = static_cast<int>(p.senderSlot);
            if (role_ == NetRole::Host && peerIdx >= 0 && impl_->peers[peerIdx].playerSlot > 0) {
                slot = impl_->peers[peerIdx].playerSlot;
                p.senderSlot = static_cast<uint8_t>(slot);
                // Relay to all other connected clients
                uint8_t relayBuf[sizeof(PacketHeader) + sizeof(PayloadQuickChat)]{};
                PacketHeader rh{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgQuickChat };
                std::memcpy(relayBuf, &rh, sizeof(rh));
                std::memcpy(relayBuf + sizeof(rh), &p, sizeof(p));
                for (int i = 0; i < 8; ++i) {
                    if (i != peerIdx && impl_->peers[i].active && impl_->peers[i].playerSlot > 0) {
                        impl_->SendRawToPeer(i, relayBuf, sizeof(relayBuf), true);
                    }
                }
            }
            PushChatMessage(slot, p.msgId, p.senderName);
            break;
        }
        case MsgDmFire: {
            if (state_ != NetConnState::InRace || blen < sizeof(NetDmFirePacket) || peerIdx < 0) break;
            NetDmFirePacket f{};
            std::memcpy(&f, body, sizeof(f));
            if (!IsValidDmFire(f)) break;
            if (role_ == NetRole::Host) {
                // A client may only fire its own car; the shot is then shown to every other client
                const int slot = impl_->peers[peerIdx].playerSlot;
                if (slot <= 0 || !impl_->peers[peerIdx].inMatch || static_cast<int>(f.shooterId) != slot) break;
                uint8_t relay[sizeof(PacketHeader) + sizeof(NetDmFirePacket)]{};
                PacketHeader rh{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmFire };
                std::memcpy(relay, &rh, sizeof(rh));
                std::memcpy(relay + sizeof(rh), &f, sizeof(f));
                for (int i = 0; i < 8; ++i) {
                    if (i != peerIdx && impl_->peers[i].active && impl_->peers[i].inMatch) {
                        impl_->SendRawToPeer(i, relay, sizeof(relay), f.weaponKind != 0);
                    }
                }
            }
            if (incomingDmFires_.size() < kMaxQueuedDmPackets) incomingDmFires_.push_back(f);
            break;
        }
        case MsgDmEvent: {
            if (role_ != NetRole::Client || state_ != NetConnState::InRace || blen < sizeof(PayloadDmEventHead)) break;
            PayloadDmEventHead head{};
            std::memcpy(&head, body, sizeof(head));
            if (head.matchTag != raceConfig_.matchTag || head.count > kDmEventsPerPacket ||
                blen < sizeof(head) + head.count * sizeof(NetDmEventPacket)) break;
            for (uint32_t i = 0; i < head.count; ++i) {
                NetDmEventPacket ev{};
                std::memcpy(&ev, body + sizeof(head) + i * sizeof(ev), sizeof(ev));
                if (head.firstIndex != kDmUnreliableIndex) {
                    if (head.firstIndex + i != impl_->dmRxNext) continue; // Duplicate, or a gap that will be resent
                    if (incomingDmEvents_.size() >= kMaxQueuedDmPackets) break;
                    ++impl_->dmRxNext;
                } else if (ev.kind != static_cast<uint8_t>(DmNetEventKind::HitConfirm)) {
                    continue;
                }
                if (IsValidDmEvent(ev) && incomingDmEvents_.size() < kMaxQueuedDmPackets) incomingDmEvents_.push_back(ev);
            }
            if (head.firstIndex != kDmUnreliableIndex) {
                uint8_t ack[sizeof(PacketHeader) + sizeof(PayloadDmEventAck)]{};
                PacketHeader ah{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgDmEventAck };
                PayloadDmEventAck ap{ raceConfig_.matchTag, impl_->dmRxNext };
                std::memcpy(ack, &ah, sizeof(ah));
                std::memcpy(ack + sizeof(ah), &ap, sizeof(ap));
                impl_->SendToHost(ack, sizeof(ack), false);
            }
            break;
        }
        case MsgDmEventAck: {
            if (role_ != NetRole::Host || peerIdx < 0 || blen < sizeof(PayloadDmEventAck)) break;
            PayloadDmEventAck ack{};
            std::memcpy(&ack, body, sizeof(ack));
            PeerEndpoint& p = impl_->peers[peerIdx];
            if (ack.matchTag != raceConfig_.matchTag || !p.inMatch || ack.nextIndex > p.dmSent) break;
            p.dmAcked = std::max(p.dmAcked, ack.nextIndex);
            break;
        }
        case MsgDmScoreSync: {
            if (role_ != NetRole::Client || state_ != NetConnState::InRace || blen < sizeof(NetDmScoreSyncPacket)) break;
            std::memcpy(&latestDmScoreSync_, body, sizeof(latestDmScoreSync_));
            dmScoreSyncPending_ = true;
            break;
        }
        case MsgDmTraffic: {
            if (role_ != NetRole::Client || state_ != NetConnState::InRace || blen < sizeof(NetDmTrafficPacket)) break;
            std::memcpy(&latestDmTraffic_, body, sizeof(latestDmTraffic_));
            dmTrafficPending_ = true;
            break;
        }
        case MsgDmPeds: {
            if (role_ != NetRole::Client || state_ != NetConnState::InRace || blen < sizeof(NetDmPedPacket) || incomingPeds_.size() > 64) break;
            NetDmPedPacket p{};
            std::memcpy(&p, body, sizeof(p));
            incomingPeds_.push_back(p);
            break;
        }
        case MsgVoiceFlags: {
            if (role_ != NetRole::Host || backend_ != NetBackend::EosP2P || peerIdx < 0 || blen < 1) break;
            const int slot = impl_->peers[peerIdx].playerSlot;
            if (slot <= 0 || slot >= kVoiceSlots) break;
            const uint8_t flags = body[0] & (VoiceFlagOn | VoiceFlagKill | VoiceFlagTalk);
            const bool changed = flags != voiceFlags_[slot];
            voiceFlags_[slot] = flags;
            if (changed) HostBroadcastVoice();
            break;
        }
        case MsgVoiceRoster: {
#ifdef HAVE_EOS_SDK
            if (role_ != NetRole::Client || backend_ != NetBackend::EosP2P || blen < sizeof(PayloadVoiceRoster) || !impl_->eos.voiceOk) break;
            PayloadVoiceRoster p{};
            std::memcpy(&p, body, sizeof(p));
            for (int i = 0; i < kVoiceSlots; ++i) {
                p.user[i][sizeof(p.user[i]) - 1] = '\0';
                if (i == localSlot_) continue;
                voiceFlags_[i] = p.flags[i] & (VoiceFlagOn | VoiceFlagKill | VoiceFlagTalk);
                impl_->voiceUser[i] = p.user[i][0] ? impl_->eos.ProductUserId_FromString(p.user[i]) : nullptr;
            }
#endif
            break;
        }
        default:
            break;
    }
}

void NetSession::Update(float dt) {
    sessionClock_ += dt;
    if (quickChatCooldown_ > 0.0f) {
        quickChatCooldown_ = std::max(0.0f, quickChatCooldown_ - dt);
    }
    for (auto it = chatFeed_.begin(); it != chatFeed_.end(); ) {
        it->timer -= dt;
        if (it->timer <= 0.0f) it = chatFeed_.erase(it);
        else ++it;
    }

#ifdef HAVE_EOS_SDK
    if (impl_->platform) {
        impl_->eos.Platform_Tick(impl_->platform);
    }

    // Debounced publication of EOS lobby public attributes (avoids rate-limiting while cycling tracks)
    if (impl_->eosMetaDirty && backend_ == NetBackend::EosP2P && role_ == NetRole::Host && !impl_->activeLobbyId.empty()) {
        impl_->eosMetaDebounce -= dt;
        if (impl_->eosMetaDebounce <= 0.0f) {
            impl_->PublishEosLobbyAttributes();
        }
    }

    // Drain incoming EOS P2P packets
    if (backend_ == NetBackend::EosP2P && impl_->p2pHandle && impl_->localUser) {
        for (int iter = 0; iter < 64; ++iter) {
            EOS_P2P_GetNextReceivedPacketSizeOptions szOpts{};
            szOpts.ApiVersion       = EOS_P2P_GETNEXTRECEIVEDPACKETSIZE_API_LATEST;
            szOpts.LocalUserId      = impl_->localUser;
            szOpts.RequestedChannel = nullptr;
            uint32_t nextSize = 0;
            if (impl_->eos.P2P_GetNextReceivedPacketSize(impl_->p2pHandle, &szOpts, &nextSize) != EOS_EResult::EOS_Success) {
                break;
            }
            uint8_t buf[EOS_P2P_MAX_PACKET_SIZE]{};
            EOS_P2P_ReceivePacketOptions rOpts{};
            rOpts.ApiVersion       = EOS_P2P_RECEIVEPACKET_API_LATEST;
            rOpts.LocalUserId      = impl_->localUser;
            rOpts.MaxDataSizeBytes = sizeof(buf);
            rOpts.RequestedChannel = nullptr;

            EOS_ProductUserId peerUid = nullptr;
            EOS_P2P_SocketId  sid{};
            uint8_t  channel = 0;
            uint32_t written = 0;
            if (impl_->eos.P2P_ReceivePacket(impl_->p2pHandle, &rOpts, &peerUid, &sid, &channel, buf, &written) != EOS_EResult::EOS_Success) {
                break;
            }
            int pIdx = (role_ == NetRole::Client) ? 0 : impl_->FindOrAddEosPeer(peerUid, sessionClock_);
            if (role_ == NetRole::Client) impl_->hostLastHeard = sessionClock_;
            HandleIncomingPacket(pIdx, buf, written);
        }
    }
#endif

    // Drain incoming LAN UDP packets
    if (backend_ == NetBackend::LanUdp && impl_->udpSock != INVALID_SOCKET) {
        uint8_t buf[1400]{};
        for (int iter = 0; iter < 64; ++iter) {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int recvd = recvfrom(impl_->udpSock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                 reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (recvd <= 0) break;

            // Validate protocol header BEFORE touching peer table or hostLastHeard (prevents UDP spoofing/DoS)
            if (static_cast<size_t>(recvd) < sizeof(PacketHeader)) continue;
            PacketHeader qh{};
            std::memcpy(&qh, buf, sizeof(qh));
            if (qh.magic0 != kProtoMagic0 || qh.magic1 != kProtoMagic1 || qh.version != kProtoVer) {
                continue;
            }

            // Respond directly to LAN Server Browser queries without adding the scanner as a lobby peer
            if (role_ == NetRole::Host && qh.type == MsgServerQuery &&
                static_cast<size_t>(recvd) >= sizeof(PacketHeader) + sizeof(PayloadServerQuery)) {
                PayloadServerQuery q{};
                std::memcpy(&q, buf + sizeof(PacketHeader), sizeof(q));

                uint8_t resp[sizeof(PacketHeader) + sizeof(PayloadServerInfo)]{};
                PacketHeader rh{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgServerInfo };
                PayloadServerInfo info{};
                info.probeNonce    = q.probeNonce;
                info.echoSentClock = q.sentClock;
                info.playerCount   = static_cast<uint8_t>(std::clamp(GetConnectedCount(), 1, kNet.maxHumanPlayers));
                info.maxPlayers    = static_cast<uint8_t>(kNet.maxHumanPlayers);
                info.inRace        = (state_ == NetConnState::InRace) ? 1u : 0u;
                info.hostVehicle   = static_cast<uint8_t>(players_.empty() ? DmArchetype::ArmoredMuscle : players_[0].vehicle);
                CopyName(info.hostName, players_.empty() ? impl_->localName : players_[0].name);
                info.cfg           = PackRaceConfig(raceConfig_);
                std::memcpy(resp, &rh, sizeof(rh));
                std::memcpy(resp + sizeof(rh), &info, sizeof(info));
                sendto(impl_->udpSock, reinterpret_cast<const char*>(resp), static_cast<int>(sizeof(resp)), 0,
                       reinterpret_cast<const sockaddr*>(&from), sizeof(from));
                continue;
            }

            if (role_ == NetRole::Client) {
                if (from.sin_addr.s_addr != impl_->lanHostAddr.sin_addr.s_addr ||
                    from.sin_port != impl_->lanHostAddr.sin_port) {
                    continue;
                }
                impl_->hostLastHeard = sessionClock_;
                HandleIncomingPacket(0, buf, static_cast<size_t>(recvd));
            } else {
                int pIdx = impl_->FindOrAddUdpPeer(from, sessionClock_);
                HandleIncomingPacket(pIdx, buf, static_cast<size_t>(recvd));
            }
        }
    }

    // Non-blocking Server Browser poll & periodic refresh (EOS Online + LAN UDP)
    if (impl_->browseActive) {
        if (browserScanTimer_ > 0.0f) {
            browserScanTimer_ = std::max(0.0f, browserScanTimer_ - dt);
        }
        browserRefreshAccum_ += dt;
        if (browserRefreshAccum_ >= kNet.browserRefreshSec) {
            RefreshServerList();
        }

        bool serversDirty = false;
        if (impl_->browseSock != INVALID_SOCKET) {
            uint8_t buf[1400]{};
            for (int iter = 0; iter < 32; ++iter) {
                sockaddr_in from{};
                int fromLen = sizeof(from);
                int recvd = recvfrom(impl_->browseSock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                     reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (recvd <= 0) break;
                if (static_cast<size_t>(recvd) < sizeof(PacketHeader) + sizeof(PayloadServerInfo)) continue;

                PacketHeader rh{};
                std::memcpy(&rh, buf, sizeof(rh));
                if (rh.magic0 != kProtoMagic0 || rh.magic1 != kProtoMagic1 ||
                    rh.version != kProtoVer || rh.type != MsgServerInfo) {
                    continue;
                }
                PayloadServerInfo info{};
                std::memcpy(&info, buf + sizeof(PacketHeader), sizeof(info));
                info.hostName[sizeof(info.hostName) - 1] = '\0';
                if (info.probeNonce != browserProbeNonce_ || !std::isfinite(info.echoSentClock)) {
                    continue;
                }

                char ipStr[64]{};
                if (!inet_ntop(AF_INET, &from.sin_addr, ipStr, sizeof(ipStr))) continue;
                uint16_t srcPort = ntohs(from.sin_port);
                int rttMs = std::clamp(static_cast<int>(std::round((sessionClock_ - info.echoSentClock) * 1000.0f)), 1, 999);

                NetServerEntry* existing = nullptr;
                for (auto& e : discoveredServers_) {
                    if (e.backend == NetBackend::LanUdp && e.address == ipStr && e.port == srcPort) {
                        existing = &e;
                        break;
                    }
                }
                if (!existing) {
                    if (discoveredServers_.size() >= 48) continue;
                    discoveredServers_.push_back(NetServerEntry{});
                    existing = &discoveredServers_.back();
                }
                existing->backend     = NetBackend::LanUdp;
                existing->address     = ipStr;
                existing->port        = srcPort;
                CopyName(existing->hostName, info.hostName[0] ? info.hostName : "HOTE LAN");
                existing->playerCount = std::clamp(static_cast<int>(info.playerCount), 1, kNet.maxHumanPlayers);
                existing->maxPlayers  = std::clamp(static_cast<int>(info.maxPlayers), 2, kNet.maxHumanPlayers);
                existing->inRace      = (info.inRace != 0);
                existing->hostVehicle = ToArchetype(info.hostVehicle);
                existing->pingMs      = rttMs;
                existing->raceConfig  = UnpackRaceConfig(info.cfg);
                existing->lastSeenSec = sessionClock_;
                serversDirty = true;
            }
        }

        // Purge timed-out LAN servers (EOS entries are refreshed directly by OnEosLobbySearchComplete)
        for (auto it = discoveredServers_.begin(); it != discoveredServers_.end(); ) {
            if (it->backend == NetBackend::LanUdp && (sessionClock_ - it->lastSeenSec) > kNet.browserEntryTimeoutSec) {
                it = discoveredServers_.erase(it);
                serversDirty = true;
            } else {
                ++it;
            }
        }
        if (serversDirty) {
            SortDiscoveredServers();
        }
    }

    if (role_ == NetRole::Host && state_ == NetConnState::InRace) impl_->FlushDmEvents(dt);

    // Periodic lobby snapshot (host) / hello retry (client before slot assigned)
    if (state_ == NetConnState::InLobby) {
        lobbySyncAccum_ += dt;
        if (lobbySyncAccum_ >= 1.0f / kNet.lobbySyncHz) {
            lobbySyncAccum_ = 0.0f;
            if (role_ == NetRole::Host) {
                HostBroadcastLobbySnapshot();
            } else if (role_ == NetRole::Client && localSlot_ < 0) {
                ClientSendHello();
            }
        }
    }

    // Periodic ping & timeout check
    if (state_ == NetConnState::InLobby || state_ == NetConnState::InRace) {
        pingAccum_ += dt;
        if (pingAccum_ >= 1.0f) {
            pingAccum_ = 0.0f;
            uint8_t buf[sizeof(PacketHeader) + sizeof(PayloadPing)]{};
            PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgPing };
            PayloadPing  p{ sessionClock_ };
            std::memcpy(buf, &h, sizeof(h));
            std::memcpy(buf + sizeof(h), &p, sizeof(p));
            if (role_ == NetRole::Client) {
                impl_->SendToHost(buf, sizeof(buf), false);
            } else if (role_ == NetRole::Host) {
                impl_->BroadcastToClients(buf, sizeof(buf), false);
            }
        }

        // Timeout inactive peers
        if (role_ == NetRole::Host) {
            bool changed = false;
            for (int i = 0; i < 8; ++i) {
                if (impl_->peers[i].active && (sessionClock_ - impl_->peers[i].lastHeard) > kNet.peerTimeoutSec) {
                    int slot = impl_->peers[i].playerSlot;
                    if (slot > 0 && slot < kNet.maxHumanPlayers) {
                        players_[slot] = NetLobbyPlayer{};
                        players_[slot].slot = slot;
                        changed = true;
                    }
                    impl_->peers[i] = PeerEndpoint{};
                }
            }
            if (changed && state_ == NetConnState::InLobby) {
                HostBroadcastLobbySnapshot();
            }
        } else if (role_ == NetRole::Client) {
            if ((sessionClock_ - impl_->hostLastHeard) > kNet.peerTimeoutSec) {
                disconnectReason_    = "Connexion perdue avec l'hote (delai depasse)";
                disconnectedPending_ = true;
                LeaveLobby();
            }
        }
    }
}

bool NetSession::ConsumeRaceStartedEvent(NetRaceConfig& outCfg, int& outLocalSlot) {
    if (!raceStartedPending_) return false;
    raceStartedPending_ = false;
    outCfg       = raceConfig_;
    outLocalSlot = std::max(0, localSlot_);
    return true;
}

bool NetSession::ConsumeReturnToLobbyEvent() {
    if (!returnToLobbyPending_) return false;
    returnToLobbyPending_ = false;
    return true;
}

bool NetSession::ConsumeDisconnectedEvent(std::string& outReason) {
    if (!disconnectedPending_) return false;
    disconnectedPending_ = false;
    outReason = disconnectReason_;
    return true;
}

void NetSession::ConsumeCarPackets(std::vector<NetCarPacket>& outPackets) {
    outPackets.swap(incomingCarPackets_);
    incomingCarPackets_.clear();
}

int NetSession::GetConnectedCount() const {
    int n = 0;
    for (const auto& p : players_) {
        if (p.connected) ++n;
    }
    return n;
}

void NetSession::StartServerBrowse(uint16_t probePort) {
    if (impl_->EnsureWsa() && impl_->browseSock == INVALID_SOCKET) {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s != INVALID_SOCKET) {
            u_long nonBlock = 1;
            ioctlsocket(s, FIONBIO, &nonBlock);
            BOOL bcast = TRUE;
            setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
            impl_->browseSock = s;
        }
    }
    impl_->browseActive = true;
    RefreshServerList(probePort);
}

void NetSession::RefreshServerList(uint16_t probePort) {
    if (!impl_->browseActive) return;

    const uint16_t targetPort = (probePort != 0) ? probePort : kNet.lanDefaultPort;
    browserProbeNonce_++;
    browserScanTimer_    = kNet.browserScanWindowSec;
    browserRefreshAccum_ = 0.0f;

    // 1. Online EOS Lobby Search (discovers all public online lobbies in bucket APEXDM:V1)
#ifdef HAVE_EOS_SDK
    if (impl_->eosLoggedIn) {
        impl_->TriggerEosLobbySearch();
    }
#endif

    // 2. Local LAN UDP broadcast + loopback probe
    if (impl_->browseSock != INVALID_SOCKET) {
        uint8_t pkt[sizeof(PacketHeader) + sizeof(PayloadServerQuery)]{};
        PacketHeader h{ kProtoMagic0, kProtoMagic1, kProtoVer, MsgServerQuery };
        PayloadServerQuery q{ browserProbeNonce_, sessionClock_ };
        std::memcpy(pkt, &h, sizeof(h));
        std::memcpy(pkt + sizeof(h), &q, sizeof(q));

        // Probe 1: LAN broadcast (discovers hosts on the local network)
        sockaddr_in bcastAddr{};
        bcastAddr.sin_family      = AF_INET;
        bcastAddr.sin_port        = htons(targetPort);
        bcastAddr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        sendto(impl_->browseSock, reinterpret_cast<const char*>(pkt), static_cast<int>(sizeof(pkt)), 0,
               reinterpret_cast<const sockaddr*>(&bcastAddr), sizeof(bcastAddr));

        // Probe 2: Localhost (discovers a second game window hosting on the same PC)
        sockaddr_in loopAddr{};
        loopAddr.sin_family      = AF_INET;
        loopAddr.sin_port        = htons(targetPort);
        loopAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sendto(impl_->browseSock, reinterpret_cast<const char*>(pkt), static_cast<int>(sizeof(pkt)), 0,
               reinterpret_cast<const sockaddr*>(&loopAddr), sizeof(loopAddr));
    }
}

void NetSession::StopServerBrowse() {
    impl_->browseActive  = false;
    browserScanTimer_    = 0.0f;
    browserRefreshAccum_ = 0.0f;
    discoveredServers_.clear();
#ifdef HAVE_EOS_SDK
    impl_->eosSearchQueued = false;
    impl_->ReleaseFoundEosLobbies();
#endif
    if (impl_->browseSock != INVALID_SOCKET) {
        closesocket(impl_->browseSock);
        impl_->browseSock = INVALID_SOCKET;
    }
}

bool NetSession::IsBrowsingServers() const {
    return impl_->browseActive;
}

bool NetSession::IsBrowserSearching() const {
#ifdef HAVE_EOS_SDK
    if (impl_->eosSearchInFlight) return true;
#endif
    return browserScanTimer_ > 0.0f;
}

} // namespace game
