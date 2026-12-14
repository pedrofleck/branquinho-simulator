#include "bus_replay.h"
#include "bus.h"
#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

BusReplay g_BusReplay;

namespace
{
    enum ReplayFlagBits : uint32_t
    {
        kFlagEngineOn           = 1u << 0,
        kFlagThrottleActive     = 1u << 1,
        kFlagBrakePedalActive   = 1u << 2,
        kFlagMainHeadlightOn    = 1u << 3,
        kFlagHighBeam           = 1u << 4,
        kFlagBrakeLightsActive  = 1u << 5,
        kFlagReverseLightActive = 1u << 6,
        kFlagHandbrakeActive    = 1u << 7,
        kFlagBurnoutActive      = 1u << 8,
        kFlagFrontDoorTarget    = 1u << 9,
        kFlagRearDoorTarget     = 1u << 10
    };

    float Lerp(float a, float b, float alpha)
    {
        return a + (b - a) * alpha;
    }

    float LerpAngle(float a, float b, float alpha)
    {
        const float dy = std::atan2(std::sin(b - a), std::cos(b - a));
        return a + alpha * dy;
    }

    void EnsureRoutesDirectory()
    {
#if defined(_WIN32)
        _mkdir("../../data");
        _mkdir("../../data/routes");
#else
        mkdir("../../data", 0755);
        mkdir("../../data/routes", 0755);
#endif
    }
} // namespace

BusReplayFrame BusReplay::CaptureFrame(float t, const Bus& bus)
{
    BusReplayFrame f{};
    f.t                  = t;
    f.pos_x              = bus.position.x;
    f.pos_y              = bus.position.y;
    f.pos_z              = bus.position.z;
    f.yaw                = bus.yaw;
    f.pitch              = bus.pitch;
    f.roll               = bus.roll;
    f.speed              = bus.speed;
    f.steering_angle     = bus.steering_angle;
    f.wheel_angle        = bus.wheel_angle;
    f.rear_wheel_angle   = bus.rear_wheel_angle;
    f.wheel_offset_fl    = bus.wheel_offset_fl;
    f.wheel_offset_fr    = bus.wheel_offset_fr;
    f.wheel_offset_rl    = bus.wheel_offset_rl;
    f.wheel_offset_rr    = bus.wheel_offset_rr;
    f.front_door_open    = bus.front_door_open;
    f.rear_door_open     = bus.rear_door_open;
    f.longitudinal_accel = bus.longitudinal_accel;
    f.lateral_accel      = bus.lateral_accel;
    f.brake_force        = bus.brake_force;
    f.terrain_pitch      = bus.terrain_pitch;
    f.gear               = bus.gear;
    f.headlight_state    = bus.headlight_state;
    f.blinker_mode       = static_cast<int>(bus.blinker_mode);

    uint32_t flags = 0;
    if (bus.engine_on)            flags |= kFlagEngineOn;
    if (bus.throttle_active)      flags |= kFlagThrottleActive;
    if (bus.brake_pedal_active)   flags |= kFlagBrakePedalActive;
    if (bus.main_headlight_on)    flags |= kFlagMainHeadlightOn;
    if (bus.IsHighBeamActive())   flags |= kFlagHighBeam;
    if (bus.brake_lights_active)  flags |= kFlagBrakeLightsActive;
    if (bus.reverse_light_active) flags |= kFlagReverseLightActive;
    if (bus.handbrake_active)     flags |= kFlagHandbrakeActive;
    if (bus.is_burnout_active)    flags |= kFlagBurnoutActive;
    if (bus.front_door_target)    flags |= kFlagFrontDoorTarget;
    if (bus.rear_door_target)     flags |= kFlagRearDoorTarget;
    f.flags = flags;
    return f;
}

void BusReplay::ApplyFrame(const BusReplayFrame& frame, Bus& bus)
{
    bus.position.x         = frame.pos_x;
    bus.position.y         = frame.pos_y;
    bus.position.z         = frame.pos_z;
    bus.position.w         = 1.0f;
    bus.heave              = frame.pos_y;
    bus.yaw                = frame.yaw;
    bus.pitch              = frame.pitch;
    bus.roll               = frame.roll;
    bus.speed              = frame.speed;
    bus.steering_angle     = frame.steering_angle;
    bus.wheel_angle        = frame.wheel_angle;
    bus.rear_wheel_angle   = frame.rear_wheel_angle;
    bus.wheel_offset_fl    = frame.wheel_offset_fl;
    bus.wheel_offset_fr    = frame.wheel_offset_fr;
    bus.wheel_offset_rl    = frame.wheel_offset_rl;
    bus.wheel_offset_rr    = frame.wheel_offset_rr;
    bus.front_door_open    = frame.front_door_open;
    bus.rear_door_open     = frame.rear_door_open;
    bus.longitudinal_accel = frame.longitudinal_accel;
    bus.lateral_accel      = frame.lateral_accel;
    bus.brake_force        = frame.brake_force;
    bus.terrain_pitch      = frame.terrain_pitch;

    bus.gear                 = frame.gear;
    bus.headlight_state      = frame.headlight_state;
    bus.blinker_mode         = static_cast<Bus::BlinkerMode>(frame.blinker_mode);
    bus.engine_on            = (frame.flags & kFlagEngineOn) != 0;
    bus.throttle_active      = (frame.flags & kFlagThrottleActive) != 0;
    bus.brake_pedal_active   = (frame.flags & kFlagBrakePedalActive) != 0;
    bus.main_headlight_on    = (frame.flags & kFlagMainHeadlightOn) != 0;
    bus.high_beam_latched    = (frame.flags & kFlagHighBeam) != 0;
    bus.high_beam_held       = false;
    bus.brake_lights_active  = (frame.flags & kFlagBrakeLightsActive) != 0;
    bus.reverse_light_active = (frame.flags & kFlagReverseLightActive) != 0;
    bus.handbrake_active     = (frame.flags & kFlagHandbrakeActive) != 0;
    bus.handbrake_engaged    = bus.handbrake_active;
    bus.is_burnout_active    = (frame.flags & kFlagBurnoutActive) != 0;
    bus.front_door_target    = (frame.flags & kFlagFrontDoorTarget) != 0;
    bus.rear_door_target     = (frame.flags & kFlagRearDoorTarget) != 0;
}

void BusReplay::SyncAudio(const Bus& bus, BusAudio& audio)
{
    if (bus.engine_on && audio.GetState() == BusAudio::Off)
        audio.StartEngine();
    else if (!bus.engine_on && audio.GetState() == BusAudio::Running)
        audio.StopEngine();
}

void BusReplay::StartRecording(const Bus& bus)
{
    frames.clear();
    recording        = true;
    playing          = false;
    record_time      = 0.0f;
    last_sample_time = 0.0f;
    frames.push_back(CaptureFrame(0.0f, bus));
    printf("Replay (F1): GRAVACAO INICIADA\n");
}

void BusReplay::StopRecording(const Bus& bus, const char* path)
{
    if (!recording)
        return;

    if (record_time > last_sample_time)
        frames.push_back(CaptureFrame(record_time, bus));

    recording = false;
    SaveToFile(path);
    printf("Replay (F1): GRAVACAO FINALIZADA (%.2fs, %zu quadros) -> %s\n",
           GetDuration(), frames.size(), path);
}

void BusReplay::ToggleRecording(const Bus& bus)
{
    if (recording)
        StopRecording(bus);
    else
        StartRecording(bus);
}

bool BusReplay::StartPlayback(Bus& bus, BusAudio& audio, const char* path)
{
    if (recording)
        StopRecording(bus, path);

    if (frames.empty())
        LoadFromFile(path);

    if (frames.size() < 2)
    {
        printf("Replay (F2): nenhuma rota gravada encontrada em %s.\n", path);
        return false;
    }

    playback_time   = 0.0f;
    playback_cursor = 0;
    playing         = true;

    bus.keyW = bus.keyA = bus.keyS = bus.keyD = bus.keySpace = false;
    ApplyFrame(frames.front(), bus);
    SyncAudio(bus, audio);

    printf("Replay (F2): REPRODUCAO INICIADA (%.2fs, %zu quadros, loop=%s)\n",
           GetDuration(), frames.size(), loop_enabled ? "ON" : "OFF");
    return true;
}

void BusReplay::StopPlayback(Bus& bus)
{
    if (!playing)
        return;

    playing                    = false;
    bus.suspension_initialized = false;
    bus.heave                  = bus.position.y;
    bus.heave_vel              = 0.0f;
    bus.pitch_vel              = 0.0f;
    bus.roll_vel               = 0.0f;
    bus.prev_speed             = bus.speed;
    bus.keyW = bus.keyA = bus.keyS = bus.keyD = bus.keySpace = false;
    printf("Replay (F2): REPRODUCAO PARADA\n");
}

void BusReplay::TogglePlayback(Bus& bus, BusAudio& audio)
{
    if (playing)
        StopPlayback(bus);
    else
        StartPlayback(bus, audio);
}

void BusReplay::ToggleLoop()
{
    loop_enabled = !loop_enabled;
    printf("Replay Loop (Shift+F2): %s\n", loop_enabled ? "ATIVADO" : "DESATIVADO");
}

void BusReplay::UpdateRecording(double deltaT, const Bus& bus)
{
    if (!recording)
        return;

    record_time += static_cast<float>(deltaT);
    if (record_time - last_sample_time >= kSampleInterval)
    {
        frames.push_back(CaptureFrame(record_time, bus));
        last_sample_time = record_time;
    }
}

void BusReplay::UpdatePlayback(double deltaT, Bus& bus, BusAudio& audio)
{
    if (!playing || frames.size() < 2)
        return;

    playback_time += static_cast<float>(deltaT);
    const float duration = frames.back().t;
    if (duration <= 1e-4f)
    {
        StopPlayback(bus);
        return;
    }

    if (playback_time >= duration)
    {
        if (loop_enabled)
        {
            playback_time   = std::fmod(playback_time, duration);
            playback_cursor = 0;
        }
        else
        {
            ApplyFrame(frames.back(), bus);
            SyncAudio(bus, audio);
            StopPlayback(bus);
            return;
        }
    }

    while (playback_cursor + 2 < frames.size() && frames[playback_cursor + 1].t < playback_time)
        ++playback_cursor;

    const BusReplayFrame& a = frames[playback_cursor];
    const BusReplayFrame& b = frames[playback_cursor + 1];

    const float denom = std::max(1e-6f, b.t - a.t);
    const float alpha = std::max(0.0f, std::min(1.0f, (playback_time - a.t) / denom));

    ApplyFrame(a, bus);

    bus.position.x         = Lerp(a.pos_x, b.pos_x, alpha);
    bus.position.y         = Lerp(a.pos_y, b.pos_y, alpha);
    bus.position.z         = Lerp(a.pos_z, b.pos_z, alpha);
    bus.heave              = bus.position.y;
    bus.yaw                = LerpAngle(a.yaw, b.yaw, alpha);
    bus.pitch              = Lerp(a.pitch, b.pitch, alpha);
    bus.roll               = Lerp(a.roll, b.roll, alpha);
    bus.speed              = Lerp(a.speed, b.speed, alpha);
    bus.steering_angle     = Lerp(a.steering_angle, b.steering_angle, alpha);
    bus.wheel_angle        = Lerp(a.wheel_angle, b.wheel_angle, alpha);
    bus.rear_wheel_angle   = Lerp(a.rear_wheel_angle, b.rear_wheel_angle, alpha);
    bus.wheel_offset_fl    = Lerp(a.wheel_offset_fl, b.wheel_offset_fl, alpha);
    bus.wheel_offset_fr    = Lerp(a.wheel_offset_fr, b.wheel_offset_fr, alpha);
    bus.wheel_offset_rl    = Lerp(a.wheel_offset_rl, b.wheel_offset_rl, alpha);
    bus.wheel_offset_rr    = Lerp(a.wheel_offset_rr, b.wheel_offset_rr, alpha);
    bus.front_door_open    = Lerp(a.front_door_open, b.front_door_open, alpha);
    bus.rear_door_open     = Lerp(a.rear_door_open, b.rear_door_open, alpha);
    bus.longitudinal_accel = Lerp(a.longitudinal_accel, b.longitudinal_accel, alpha);
    bus.lateral_accel      = Lerp(a.lateral_accel, b.lateral_accel, alpha);
    bus.brake_force        = Lerp(a.brake_force, b.brake_force, alpha);
    bus.terrain_pitch      = Lerp(a.terrain_pitch, b.terrain_pitch, alpha);

    if (bus.blinker_mode != Bus::BLINKER_OFF)
        bus.blinker_timer += deltaT;
    else
        bus.blinker_timer = 0.0;

    SyncAudio(bus, audio);
}

bool BusReplay::SaveToFile(const char* path) const
{
    EnsureRoutesDirectory();
    std::FILE* fp = std::fopen(path, "w");
    if (!fp)
    {
        fprintf(stderr, "Replay: falha ao abrir %s para escrita.\n", path);
        return false;
    }

    std::fprintf(fp, "BUS_REPLAY_V1\n");
    std::fprintf(fp, "%zu\n", frames.size());
    for (size_t i = 0; i < frames.size(); ++i)
    {
        const BusReplayFrame& f = frames[i];
        std::fprintf(
            fp,
            "%.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %d %d %d %u\n",
            f.t, f.pos_x, f.pos_y, f.pos_z,
            f.yaw, f.pitch, f.roll,
            f.speed, f.steering_angle,
            f.wheel_angle, f.rear_wheel_angle,
            f.wheel_offset_fl, f.wheel_offset_fr, f.wheel_offset_rl, f.wheel_offset_rr,
            f.front_door_open, f.rear_door_open,
            f.longitudinal_accel, f.lateral_accel,
            f.brake_force, f.terrain_pitch,
            f.gear, f.headlight_state, f.blinker_mode, f.flags
        );
    }

    std::fclose(fp);
    return true;
}

bool BusReplay::LoadFromFile(const char* path)
{
    std::FILE* fp = std::fopen(path, "r");
    if (!fp)
        return false;

    char header[32] = {};
    size_t count = 0;
    if (std::fscanf(fp, "%31s", header) != 1 || std::string(header) != "BUS_REPLAY_V1" ||
        std::fscanf(fp, "%zu", &count) != 1)
    {
        std::fclose(fp);
        return false;
    }

    std::vector<BusReplayFrame> loaded;
    loaded.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        BusReplayFrame f{};
        int read_count = std::fscanf(
            fp,
            "%f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %d %d %d %u",
            &f.t, &f.pos_x, &f.pos_y, &f.pos_z,
            &f.yaw, &f.pitch, &f.roll,
            &f.speed, &f.steering_angle,
            &f.wheel_angle, &f.rear_wheel_angle,
            &f.wheel_offset_fl, &f.wheel_offset_fr, &f.wheel_offset_rl, &f.wheel_offset_rr,
            &f.front_door_open, &f.rear_door_open,
            &f.longitudinal_accel, &f.lateral_accel,
            &f.brake_force, &f.terrain_pitch,
            &f.gear, &f.headlight_state, &f.blinker_mode, &f.flags
        );
        if (read_count != 25)
            break;
        loaded.push_back(f);
    }

    std::fclose(fp);
    if (loaded.size() < 2)
        return false;

    frames.swap(loaded);
    return true;
}
