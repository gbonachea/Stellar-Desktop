#pragma once

#include <pulse/pulseaudio.h>
#include <pulse/glib-mainloop.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace desktop::audio {

struct DeviceInfo {
    std::uint32_t index{0};
    std::string name;
    std::string description;
    std::string monitor_source;
    double volume{0.0};
    bool muted{false};
    bool is_default{false};
};

struct StreamInfo {
    std::uint32_t index{0};
    std::uint32_t sink_index{0};
    std::string application;
    std::string media_name;
    double volume{0.0};
    bool muted{false};
};

/// Asynchronous PulseAudio / pipewire-pulse client bound to the GLib main loop.
class AudioService {
public:
    AudioService();
    ~AudioService();

    AudioService(const AudioService&) = delete;
    AudioService& operator=(const AudioService&) = delete;

    bool available() const { return ready_; }
    std::string last_error() const { return last_error_; }

    std::function<void()> on_changed;

    const std::vector<DeviceInfo>& sinks() const { return sinks_; }
    const std::vector<DeviceInfo>& sources() const { return sources_; }
    const std::vector<StreamInfo>& streams() const { return streams_; }

    double output_volume() const;
    bool output_muted() const;
    std::string default_sink_name() const { return default_sink_; }
    std::string default_source_name() const { return default_source_; }

    void refresh();

    void set_output_volume(double percent);
    void adjust_output_volume(double delta);
    void set_output_mute(bool muted);
    void toggle_output_mute();

    void set_default_sink(const std::string& name);
    void set_default_source(const std::string& name);

    void set_sink_volume(std::uint32_t index, double percent);
    void set_sink_mute(std::uint32_t index, bool muted);
    void set_source_volume(std::uint32_t index, double percent);
    void set_source_mute(std::uint32_t index, bool muted);
    void set_stream_volume(std::uint32_t index, double percent);
    void set_stream_mute(std::uint32_t index, bool muted);

private:
    static void state_callback(pa_context* context, void* data);
    static void subscribe_callback(pa_context* context, pa_subscription_event_type_t type,
                                   std::uint32_t index, void* data);
    static void server_info_callback(pa_context* context, const pa_server_info* info, void* data);
    static void sink_info_callback(pa_context* context, const pa_sink_info* info, int eol, void* data);
    static void source_info_callback(pa_context* context, const pa_source_info* info, int eol,
                                     void* data);
    static void stream_info_callback(pa_context* context, const pa_sink_input_info* info, int eol,
                                     void* data);

    void finish_refresh();
    void notify_changed();
    pa_glib_mainloop* mainloop_{nullptr};
    pa_context* context_{nullptr};
    bool ready_{false};
    bool refreshing_{false};
    int pending_callbacks_{0};
    std::string last_error_;
    std::string default_sink_;
    std::string default_source_;
    std::vector<DeviceInfo> sinks_;
    std::vector<DeviceInfo> sources_;
    std::vector<StreamInfo> streams_;
};

} // namespace desktop::audio
