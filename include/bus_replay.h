#ifndef _BUS_REPLAY_H
#define _BUS_REPLAY_H

#include <cstddef>
#include <cstdint>
#include <vector>

class Bus;
class BusAudio;

// Snapshot do estado do ônibus para gravação e reprodução (Record & Replay)
struct BusReplayFrame
{
    float t;
    float pos_x, pos_y, pos_z;
    float yaw, pitch, roll;
    float speed;
    float steering_angle;
    float wheel_angle, rear_wheel_angle;
    float wheel_offset_fl, wheel_offset_fr, wheel_offset_rl, wheel_offset_rr;
    float front_door_open, rear_door_open;
    float longitudinal_accel, lateral_accel;
    float brake_force, terrain_pitch;
    int   gear, headlight_state, blinker_mode;
    uint32_t flags;
};

// Grava e reproduz trajetos dirigidos pelo jogador usando deltaT e interpolação
class BusReplay
{
public:
    static constexpr const char* kDefaultFilePath = "../../data/routes/bus_replay.txt";
    static constexpr float       kSampleInterval  = 0.025f; // 40 Hz

    void StartRecording(const Bus& bus);
    void StopRecording(const Bus& bus, const char* path = kDefaultFilePath);
    void ToggleRecording(const Bus& bus);

    bool StartPlayback(Bus& bus, BusAudio& audio, const char* path = kDefaultFilePath);
    void StopPlayback(Bus& bus);
    void TogglePlayback(Bus& bus, BusAudio& audio);

    void ToggleLoop();

    void UpdateRecording(double deltaT, const Bus& bus);
    void UpdatePlayback(double deltaT, Bus& bus, BusAudio& audio);

    bool SaveToFile(const char* path = kDefaultFilePath) const;
    bool LoadFromFile(const char* path = kDefaultFilePath);

    bool   IsRecording() const { return recording; }
    bool   IsPlaying() const { return playing; }
    bool   IsLoopEnabled() const { return loop_enabled; }
    bool   HasFrames() const { return frames.size() >= 2; }
    float  GetElapsedTime() const { return recording ? record_time : playback_time; }
    float  GetDuration() const { return frames.empty() ? 0.0f : frames.back().t; }

private:
    static BusReplayFrame CaptureFrame(float t, const Bus& bus);
    static void           ApplyFrame(const BusReplayFrame& frame, Bus& bus);
    static void           SyncAudio(const Bus& bus, BusAudio& audio);

    std::vector<BusReplayFrame> frames;
    bool   recording        = false;
    bool   playing          = false;
    bool   loop_enabled     = true;
    float  record_time      = 0.0f;
    float  last_sample_time = -1.0f;
    float  playback_time    = 0.0f;
    size_t playback_cursor  = 0;
};

extern BusReplay g_BusReplay;

#endif // _BUS_REPLAY_H
