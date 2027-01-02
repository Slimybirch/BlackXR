#pragma once
// Co-op participant state and host-routed UDP/EOS sessions, up to eight players.
// Everything here but Init runs on the game thread, inside one call of the frame function 0x20F6A0.
#include <cstdint>
#include <string>
#include <vector>

#include "kernel/kernel.h"

namespace onslaught { struct Net; }  // onslaught.h
namespace coop {
void SaveLogCopy(const char* why);  // blackquest: this copy's log kept as logs/coop_<time>_<name>.log
void SaveAllLogs();                 // and every partner's (the CO-OP tab's SAVE LOGS)

constexpr int kMaxPlayers = 8;
constexpr int kNicknameBytes = 64, kNicknameCharacters = 20;
std::string CleanNickname(const std::string& name);
void RequestNickname(const std::string& name); // save locally, broadcast on the next frame
int LocalPlayer();
int CurrentPartner();
bool Connected(int player);
int PlayerCount();
bool Hosting();
// Game-thread context for an independent participant's state and event channel.
class PartnerScope {
    int previous;
public:
    explicit PartnerScope(int player);
    ~PartnerScope();
    PartnerScope(const PartnerScope&) = delete;
};
std::string Players();

enum class Role : uint32_t { Off = 0, Host = 1, Join = 2 };

struct Server {
    std::string address, name;
    uint16_t port = 45410;
    bool busy = false;
    uint32_t session = 0;
};
struct Session {
    struct Member { int player; std::string nickname; bool local, host; };
    std::string nickname = "Player";
    std::vector<Member> members;
    Role role = Role::Off;
    bool running = false, pending = false, searching = false;
    bool online = false, online_available = false;
    uint16_t port = 45410;
    std::string status = "COOP OFF", error;
    int players = 0, capacity = kMaxPlayers;
    std::string room_code;
    std::vector<Server> servers;
};
Session GetSession();  // thread-safe copy for F10
void RequestStart(Role role, const std::string& host, uint16_t port);
void RequestOnline(Role role, const std::string& code = {});
void RequestStop();
void RequestSearch(uint16_t port);

void Init();           // the settings and the command line, the socket; before boot
bool Active();         // anything to run or draw: a partner, the echo or the probe
bool Networked();      // a role and an open socket: the partner waits on this copy's packets
bool OnslaughtHost(int& wave, int& left, bool& over);  // a joining copy: the host's onslaught waves (false: none)
bool OnslaughtHostScore(int& score, int& kills);       // and its team score and kills
bool OnslaughtHostWon();        // and it was won
bool OnslaughtPartnersShopping();  // a joining player's shop is still open
int OnslaughtHostAi();    // the host's enemies have the new brain (ons_ai.cpp): 1, 0, -1 no host
int OnslaughtHostLook();  // and its time of day (onslaught::Look), -1 none
bool OnslaughtNet(int player, onslaught::Net& out, uint32_t& session);
uint32_t OwnSession();
bool PartnerFallen(int player, float out[3]);
bool OnslaughtPartnersOut();  // every partner in onslaught is out of lives (true alone)
bool JoiningMission(); // joining/loading/catching up: wait for the host's world baseline
void MissionTick(X86Context& ctx); // follow the host's mission, after native retry flow
bool LoadMission(X86Context& ctx, int level, int difficulty, int stage = 1);
void BeginFrame(X86Context& ctx);  // queued UI commands and the partner's packets
void Control(X86Context& ctx);  // the test control channel's commands (coop_control.cpp)
void EndFrame();       // this copy's player, to the partner
void Pump();           // while a frame waits long for its drawing: the voices go on (nothing on other threads)
void KeepAlive();      // game thread, twice a second while it waits for the app to come to the front (game_host.cpp)
void MarkSimulated();  // the player update runs this frame (PhysicsTime 0x1F11CD)
void LatchCamera();    // the scene camera's view and projection are the device's (AmbientOcclusion 0x1EE9A5)
bool PartnerFeet(float out[3]);  // the partner's body in this level, in play and heard from of late
void PartnerMotion(float direction[3], float& speed);  // measured by the sender, independent of packet jitter
bool PartnerInLevel();           // heard from of late, its last load this level: in play or paused in it a while
bool PartnerAt(float out[3]);    // the partner in play in this level, this copy's world stopped or not
bool PartnerPaused();            // in this level, out of play (its pause menu, a hint, a page)
// "get me out of here": this copy's player put next to the partner, on the way the partner came. Asked from any
// thread (F8, a controller's two stick clicks held a second, the test channel); done at the next frame
void AskRescue();
void PadRescue(int port, uint16_t buttons);  // the pad thread: a controller's L3 + R3 held
uint32_t Rescues();
bool HostHeard();                // a joining copy: its host welcomed it and was heard from of late
bool InPlay();                   // the world steps and its player with it
const float* PartnerForward();   // the partner's view, its last state's forward row
void EchoHold(bool on);          // tests (--coop-echo): the echo kept as it last was
bool PartnerCrouch();            // the partner crouches
bool PartnerAim(float out[3]);   // blackquest: a VR partner's gun barrel in the world (false: none, a flat player)
bool PartnerWeapon(uint32_t& lo, uint32_t& hi);  // blackquest: the gun in the partner's hand, its type's name
// blackquest: a VR partner's real hand (0 left): its grip from the partner's feet (world axes, metres), its
// controller's pointing way and top in the world; false for a flat partner, or one not heard from of late
bool PartnerHand(int hand, float at[3], float fwd[3], float up[3]);
int PartnerOffHand();  // blackquest: its off hand on its gun: 1, 0, -1 not told (0.9.1 and before)
bool PartnerEyeFromFeet(float out[3]);  // blackquest: its camera's place from its feet (world axes)
// the partner's current unit in this level (-1 not in it), its next one activated, the unit its advance waits for
int PartnerUnit(int* next_active, int* waiting);
bool PartnerDown();  // the partner is dead in this level, waiting for the team's checkpoint
bool PartnerView(float out[4][3]);  // the partner's view in this level: right, up, forward, eye
std::string Nickname(int player);   // game thread
bool PlaceByPartner(uint8_t unit);  // this copy's player put by the partner, on its way in that unit or past it
// the partner's walk in this level as received, the points after the count 'after' (moved on); gap: some were lost
int PartnerPath(uint64_t& after, float (*out)[3], int max, bool& gap);
uint64_t PartnerPathEnd();
// a player's own time, ms, on the scale its packets' stamps are given on (coop_motion.h): what is shown of it this
// frame, and what its packets arriving now would say
bool SenderTime(int player, double& shown, double& now);
double FrameMs();
std::string MotionLine();  // the test channel's "motion"

// x and y in lines of a 480 frame from the output's top left, as the overlay's DrawText takes them
struct Marker {
    float x = 0, y = 0;
    bool on_screen = false;
    char text[96] = {};
};
bool RemoteMarker(Marker& m);  // false: no partner to show in this level and frame
// blackquest: the partners in this level for their name tags in the headset, in the game's world (metres): over the
// head (over the feet when down), its name and distance from this copy's eye; any thread, as of the last game frame
struct Tag {
    float at[3];
    float distance;
    char name[kNicknameBytes];
    bool down, paused, talking = false;
    int health;  // blackquest: percent, -1 unknown (a build that doesn't send it)
    bool enemy = false;  // blackquest: onslaught's last enemy (vr_tags.cpp), never sent
    int price = 0;       // blackquest: onslaught's weapon box, ready to be opened for this, never sent
};
int Tags(Tag* out, int max);
bool ProbeMarker(Marker& m);   // the probe's self test: a point ahead of the eye, on the crosshair when all is right
const char* Status();          // 31 characters at most
int ProbeLines(char (*lines)[32], int max);

}  // namespace coop
