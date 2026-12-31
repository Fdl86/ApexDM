#pragma once

#include "config.h"
#include "voice.h"
#include <cstdint>
#include <string>
#include <vector>

namespace game {

enum class NetBackend : int {
    None   = 0,
    EosP2P = 1, // Epic Online Services (Lobbies + P2P/Relay)
    LanUdp = 2  // Direct LAN / IP UDP (fallback & local 2-window testing)
};

enum class NetRole : int {
    None   = 0,
    Host   = 1,
    Client = 2
};

enum class NetConnState : int {
    Offline = 0,
    Initializing,
    Ready,          // Logged in / ready to create or join
    CreatingLobby,
    JoiningLobby,
    InLobby,
    InRace,
    Error
};

struct NetLobbyPlayer {
    int         slot        = -1;
    bool        connected   = false;
    bool        isHost      = false;
    bool        ready       = false;
    DmArchetype vehicle     = DmArchetype::ArmoredMuscle;
    LookCode    look = 0;
    int         pingMs      = 0;
    char        name[16]    = {};
};

struct NetRaceConfig {
    AIDifficulty  difficulty       = AIDifficulty::Normal;
    uint32_t      matchTag         = 0; // Drawn by the host at each start: rejects late packets of the previous match
    DmWinFormat   dmFormat         = DmWinFormat::TimeAndKills;
    int           dmTimeLimitSec   = 300;
    int           dmKillLimit      = 15;
    int           dmBotCount       = 10;
    uint32_t      dmCitySeed       = 2077u;
    DmCity        dmCity           = DmCity::Neon;
    DmAmbiance    dmAmbiance       = DmAmbiance::NeonRain;
    bool          dmFunctionalDamage = true;
};

// Deathmatch network packets (Host-Authoritative)
enum class DmNetEventKind : uint8_t {
    HitConfirm        = 1,
    CarExploded       = 2,
    BuildingCollapsed = 3,
    PropExploded      = 4,
    PickupTaken       = 5,
    CityEventStart    = 6, // targetId = DmCityEvent, actorId = who destroyed the carrier; pos = place
    OvertimeStart     = 7,
    MatchEnd          = 8, // actorId = overtime winner (255 = decided on score)
    Respawn           = 9, // actorId, pos, targetId = yaw * 1000
    MineExploded      = 10,
    CraneDrop         = 11, // targetId = crane, actorId = shooter, px = direction (+1 / -1)
    TankerExploded    = 12, // actorId = who destroyed it, targetId = traffic unit, pos
    CarFlipped        = 13, // actorId = Interceptor, victimId
    CarHooked         = 14, // actorId = Muscle, victimId
    CarsSwapped       = 15, // Switch: actorId = who used it, victimId = the other; flags 0 = new place of the first, 1 = of the second; pos, targetId = yaw * 1000, points = speed * 100
    StrikeZone        = 16, // Orbital strike, one event for each circle: actorId = who fired it, targetId = number (0 raises the alarm), points = ms before the impact, pos
    PotatoMoved       = 17, // actorId = who threw it, victimId = car carrying it, assistId = who had it (255 = just thrown), targetId = ms left (0 = it blows up)
    VortexOpened      = 18, // actorId, pos
    MortarShell       = 19  // actorId = who fired it, targetId = number of the shell, victimId = car it is after (255 = none), assistId: 0 = target picked, 1 = place of the impact fixed; pos = that place
};

constexpr uint8_t kNetFireLast = 15; // Highest weaponKind on the wire: the horn

struct NetDmFirePacket {
    uint8_t shooterId    = 0;
    uint8_t weaponKind   = 0; // 0=Gatling, 1..6=DmWeaponKind, 7=Flares, 8=Harpoon, 9=Bulldozer (building = targetLo + 256 * flags), 10=Switch, 11=Orbital strike, 12=Hot potato, 13=Black hole (p = where it opens), 14=Ghost; flags of the flares: 1 = missile sent back
    uint8_t lockedTarget = 255; // 255 = none
    uint8_t flags        = 0;
    float   px = 0.0f, py = 0.0f, pz = 0.0f;
    float   dx = 0.0f, dy = 0.0f, dz = 1.0f;
};

struct NetDmEventPacket {
    uint8_t kind     = 0; // DmNetEventKind
    uint8_t actorId  = 255;
    uint8_t victimId = 255;
    uint8_t assistId = 255;
    uint8_t weaponId = 0; // DmWeaponKind or 254=EnvCollapse, 253=ChainProp, 252=Ram
    uint8_t flags    = 0; // bit0:isBounty bit1:isMultiOrRevenge bit2:isSuicide
    int16_t points   = 0;
    int32_t targetId = -1; // buildingIdx / propIdx / padIdx / cityEventKind; car exploded: multi-kill + 256 * weapon left + 65536 * its rounds
    float   px = 0.0f, py = 0.0f, pz = 0.0f;
};

struct NetDmScoreEntry {
    uint8_t carId   = 0;
    uint8_t hp      = 100;
    uint8_t kills   = 0;
    uint8_t deaths  = 0;
    uint8_t assists = 0;
    uint8_t flags   = 0; // bit0:alive bit1:mostWanted
    int16_t score   = 0;
    uint8_t streak       = 0;
    uint8_t bestStreak   = 0;
    uint8_t buildings    = 0;
    uint8_t ramKills     = 0;
    uint8_t mineKills    = 0;
    uint8_t trafficKills = 0;
};

// Civilian cars & drones, simulated by the host only
inline constexpr int kDmTrafficMax = 17;

struct NetDmTrafficPacket {
    uint8_t  count     = 0;
    uint8_t  pad[3]    = {};
    uint32_t aliveMask = 0;
    float    x[kDmTrafficMax] = {}; // The three vehicles of the convoy, the golden tanker, then the mad tanker close the list
    float    z[kDmTrafficMax] = {};
};

// A slice of the pedestrians, simulated by the host only
struct NetPedEntry {
    int16_t x = 0, z = 0;  // 1/40 m
    uint8_t state = 4;     // bits 0-2: PedState, bits 3-6: car carrying it
    uint8_t pad   = 0;
};
inline constexpr int kPedsPerPacket = 40;
struct NetDmPedPacket {
    uint16_t    first = 0;
    uint16_t    count = 0;
    NetPedEntry e[kPedsPerPacket]{};
};

struct NetDmScoreSyncPacket {
    float           timeRemaining  = 300.0f;
    float           overtimeRadius = 550.0f;
    float           countdown      = 0.0f; // First start: seconds left before GO, full while the host waits
    float           skyClock       = 0.0f; // Dynamic day and weather: the clock of the host
    uint8_t         mostWantedId   = 255;
    uint8_t         overtimeActive = 0;
    uint8_t         blackoutActive = 0;
    uint8_t         entryCount     = 0;
    NetDmScoreEntry entries[12]{};
};

struct NetCarPacket {
    uint8_t  carId          = 0;
    uint8_t  flags          = 0; // bit0:alive bit1:nitro ram bit2:EMP bit3:invulnerable bit4:nitro bit5:ability charging bit6:bulldozer
    uint8_t  health         = 100;
    uint8_t  visDmgFlags    = 0; // bit0:frontDet bit1:rearDet bit2:mirrorL bit3:mirrorR
    uint16_t seq            = 0;
    uint8_t  visDmgFront    = 0; // 0..255 -> 0..1 visual bodywork damage
    uint8_t  visDmgRear     = 0;
    uint8_t  visDmgLeft     = 0;
    uint8_t  visDmgRight    = 0;
    uint8_t  visDmgEngine   = 0;
    uint8_t  pad            = 0;
    float    simTime        = 0.0f;
    float    px = 0.0f, py = 0.0f, pz = 0.0f;
    float    vx = 0.0f, vy = 0.0f, vz = 0.0f;
    float    yaw            = 0.0f;
    float    steer          = 0.0f;
    float    driftAmount    = 0.0f;
};

struct NetChatMessage {
    int     senderSlot     = -1;
    uint8_t msgId          = 0; // 0..3
    char    senderName[16] = {};
    float   timer          = 0.0f;
};

struct NetServerEntry {
    NetBackend    backend      = NetBackend::LanUdp;
    std::string   address;     // IPv4 string (LAN) or EOS LobbyId (EOS)
    uint16_t      port         = 27055;
    char          hostName[16] = {};
    int           playerCount  = 1;
    int           maxPlayers   = 8;
    bool          inRace       = false;
    DmArchetype   hostVehicle  = DmArchetype::ArmoredMuscle;
    int           pingMs       = 0; // <= 0 for EOS P2P before joining
    NetRaceConfig raceConfig{};
    float         lastSeenSec  = 0.0f;
};

struct NetEosCredentials {
    std::string productId;
    std::string sandboxId;
    std::string deploymentId;
    std::string clientId;
    std::string clientSecret;

    bool IsValid() const {
        return !productId.empty() && !sandboxId.empty() && !deploymentId.empty() &&
               !clientId.empty() && !clientSecret.empty();
    }
};

class NetSession {
public:
    NetSession();
    ~NetSession();

    // Load EOS credentials (compiled eos_config_local.h + optional dist/saves/eos.ini override)
    void Init(const std::string& savesDir);
    void Shutdown();

    // Lazy EOS login (called when entering MultiplayerMenu)
    bool EnsureEosInitialized(const char* localDisplayName);
    bool RetryEosLogin(const char* localDisplayName);

    // The EOS SDK keeps the anonymous DeviceID in the Windows user profile (outside the game folder).
    // Deletes it (blocking, a few seconds at most). Done automatically by Shutdown() for an ID created by this game
    bool ForgetEosDeviceId(float timeoutSec);
    bool WasEosDeviceIdCreated() const;

    // Tests only: drops one outgoing packet out of N (0 = off)
    void SetDebugPacketLoss(int oneOutOf);

    // Session actions
    bool CreateOnlineLobby(const Settings& hostSettings);
    bool JoinOnlineLobby(const std::string& lobbyId, const Settings& localSettings);
    bool CreateLanLobby(const Settings& hostSettings, uint16_t port = 0);
    bool JoinLanLobby(const std::string& hostIp, const Settings& localSettings, uint16_t port = 0);
    void LeaveLobby();

    // Server Browser (non-blocking EOS online lobby search + LAN UDP discovery)
    void StartServerBrowse(uint16_t probePort = 0);
    void RefreshServerList(uint16_t probePort = 0);
    void StopServerBrowse();
    bool IsBrowsingServers() const;
    bool IsBrowserSearching() const;
    const std::vector<NetServerEntry>& GetDiscoveredServers() const { return discoveredServers_; }

    // Serialization helpers for EOS public lobby metadata attributes (also used by --smoke-test)
    static std::string EncodeEosLobbyConfig(const NetRaceConfig& cfg, DmArchetype hostVehicle, bool inRace);
    static bool        DecodeEosLobbyConfig(const std::string& encoded, NetRaceConfig& outCfg,
                                            DmArchetype& outHostVehicle, bool& outInRace);

    // Lobby updates
    void SetHostRaceConfig(const Settings& hostSettings);
    void SetLocalLobbyState(bool ready, DmArchetype vehicle, LookCode look, const char* name);
    bool HostStartRace(uint32_t matchTag);
    void HostReturnToLobby();

    // Race sync
    void SendLocalCarState(const NetCarPacket& pkt);
    void HostBroadcastCarStates(const std::vector<NetCarPacket>& pkts);
    void SendDmFire(const NetDmFirePacket& pkt);
    void HostBroadcastDmEvent(const NetDmEventPacket& ev);
    void HostBroadcastDmScoreSync(const NetDmScoreSyncPacket& sync);
    void HostBroadcastDmTraffic(const NetDmTrafficPacket& pkt);
    void HostBroadcastDmPeds(const NetDmPedPacket& pkt);
    bool SendQuickChat(uint8_t msgId, const char* senderName);
    static const char* QuickChatText(uint8_t msgId);

    // Tick networking every frame (calls EOS_Platform_Tick / polls UDP + processes messages)
    void Update(float dt);

    // Event flags polled & consumed by main.cpp
    bool ConsumeRaceStartedEvent(NetRaceConfig& outCfg, int& outLocalSlot);
    bool ConsumeReturnToLobbyEvent();
    bool ConsumeDisconnectedEvent(std::string& outReason);
    void ConsumeCarPackets(std::vector<NetCarPacket>& outPackets);
    void ConsumeDmFirePackets(std::vector<NetDmFirePacket>& outPackets);
    void ConsumeDmEventPackets(std::vector<NetDmEventPacket>& outEvents);
    bool ConsumeDmScoreSync(NetDmScoreSyncPacket& outSync);
    bool ConsumeDmTraffic(NetDmTrafficPacket& outPkt);
    void ConsumeDmPeds(std::vector<NetDmPedPacket>& outPackets);

    // Voice, in Epic lobbies only. To call at every picture; frame.connected and frame.flags are filled here
    enum class VoiceState : int { None, Joining, On, NoMic, NotAllowed, Failed }; // None: no online lobby, or voice off
    void       UpdateVoice(const Settings& s, VoiceFrame frame, float dt);
    VoiceChat& Voice()                    { return voice_; }
    const VoiceChat& Voice() const        { return voice_; }
    VoiceState GetVoiceState() const      { return voiceState_; }
    uint8_t    VoiceFlagsOf(int slot) const { return slot >= 0 && slot < kVoiceSlots ? voiceFlags_[slot] : 0; }
    bool       VoiceInputActive() const;   // The SDK holds the microphone of the PC
    void       SetVoiceTest()             { voiceTest_ = true; } // Sound handed over by the test, never the microphone nor the speakers
    void       SendVoiceTest(const int16_t* samples, uint32_t frames); // 48 kHz mono, 10 ms

    // Status getters
    bool         IsEosDllAvailable() const;
    bool         IsEosLoggedIn() const;
    NetBackend   GetBackend() const        { return backend_; }
    NetRole      GetRole() const           { return role_; }
    NetConnState GetState() const          { return state_; }
    bool         IsOnlineActive() const    { return state_ == NetConnState::InLobby || state_ == NetConnState::InRace; }
    bool         IsHost() const            { return role_ == NetRole::Host; }
    int          GetLocalSlot() const      { return localSlot_; }
    int          GetConnectedCount() const;
    int          GetLocalPingMs() const    { return localPingMs_; }

    const std::string&               GetRoomCode() const      { return roomCode_; }
    const std::string&               GetStatusMessage() const { return statusMsg_; }
    const NetRaceConfig&             GetRaceConfig() const    { return raceConfig_; }
    const std::vector<NetLobbyPlayer>& GetPlayers() const     { return players_; }
    const std::vector<NetChatMessage>& GetChatMessages() const { return chatFeed_; }

private:
    struct Impl;
    Impl* impl_ = nullptr;

    std::string       savesDir_;
    NetEosCredentials creds_;
    NetBackend        backend_      = NetBackend::None;
    NetRole           role_         = NetRole::None;
    NetConnState      state_        = NetConnState::Offline;
    int               localSlot_    = 0;
    int               localPingMs_  = 0;
    std::string       roomCode_;
    std::string       statusMsg_;
    NetRaceConfig     raceConfig_{};
    std::vector<NetLobbyPlayer> players_;

    // Pending events consumed by main loop
    bool                      raceStartedPending_   = false;
    bool                      returnToLobbyPending_ = false;
    bool                      disconnectedPending_  = false;
    std::string               disconnectReason_;
    std::vector<NetCarPacket> incomingCarPackets_;
    std::vector<NetDmFirePacket>  incomingDmFires_;
    std::vector<NetDmEventPacket> incomingDmEvents_;
    bool                          dmScoreSyncPending_ = false;
    NetDmScoreSyncPacket          latestDmScoreSync_{};
    bool                          dmTrafficPending_ = false;
    NetDmTrafficPacket            latestDmTraffic_{};
    std::vector<NetDmPedPacket>   incomingPeds_;

    VoiceChat  voice_;
    VoiceState voiceState_ = VoiceState::None;
    bool       voiceTest_  = false;
    uint8_t    voiceFlags_[kVoiceSlots] = {}; // As told by the host, or by each client to the host
    uint8_t    voiceTold_  = 0;
    float      voiceTellIn_ = 0.0f;
    void       HostBroadcastVoice();

    float lobbySyncAccum_ = 0.0f;
    float pingAccum_      = 0.0f;
    float sessionClock_   = 0.0f;
    float quickChatCooldown_ = 0.0f;
    uint16_t localSeq_    = 0;
    std::vector<NetChatMessage> chatFeed_;

    // Server browser state
    float browserScanTimer_    = 0.0f;
    float browserRefreshAccum_ = 0.0f;
    uint32_t browserProbeNonce_ = 1u;
    std::vector<NetServerEntry> discoveredServers_;

    void PushChatMessage(int senderSlot, uint8_t msgId, const char* senderName);

    void LoadCredentials();
    void ResetPlayers();
    void HandleIncomingPacket(int peerHandleIdx, const uint8_t* data, size_t len);
    void HostBroadcastLobbySnapshot();
    void ClientSendHello();
    void ClientSendLobbyUpdate();
    void SortDiscoveredServers();
    void ScheduleEosLobbyMetaUpdate(bool immediate);
};

} // namespace game
