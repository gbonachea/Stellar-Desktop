#include "audio_service.hpp"

#include "desktop/common/log.hpp"

#include <pulse/glib-mainloop.h>
#include <pulse/introspect.h>
#include <pulse/subscribe.h>
#include <pulse/volume.h>

#include <algorithm>
#include <cmath>

namespace desktop::audio {

namespace {

constexpr double kNorm = static_cast<double>(PA_VOLUME_NORM);

double volume_percent(pa_volume_t volume) {
    return std::clamp(100.0 * static_cast<double>(volume) / kNorm, 0.0, 150.0);
}

pa_volume_t percent_volume(double percent) {
    const double clamped = std::clamp(percent, 0.0, 150.0);
    return static_cast<pa_volume_t>(std::llround(kNorm * clamped / 100.0));
}

std::string prop(pa_proplist* list, const char* key) {
    const char* value = list != nullptr ? pa_proplist_gets(list, key) : nullptr;
    return value != nullptr ? std::string(value) : std::string();
}

} // namespace

AudioService::AudioService() {
    mainloop_ = pa_glib_mainloop_new(nullptr);
    if (mainloop_ == nullptr) {
        last_error_ = "No se pudo crear el bucle principal de PulseAudio";
        return;
    }
    pa_mainloop_api* api = pa_glib_mainloop_get_api(mainloop_);
    context_ = pa_context_new(api, "Stellar Desktop");
    if (context_ == nullptr) {
        last_error_ = "No se pudo crear el contexto de PulseAudio";
        return;
    }
    pa_context_set_state_callback(context_, &AudioService::state_callback, this);
    if (pa_context_connect(context_, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        last_error_ = pa_strerror(pa_context_errno(context_));
        log::warning("PulseAudio no disponible: " + last_error_);
    }
}

AudioService::~AudioService() {
    if (context_ != nullptr) {
        pa_context_disconnect(context_);
        pa_context_unref(context_);
    }
    if (mainloop_ != nullptr) {
        pa_glib_mainloop_free(mainloop_);
    }
}

void AudioService::state_callback(pa_context* context, void* data) {
    auto* self = static_cast<AudioService*>(data);
    switch (pa_context_get_state(context)) {
    case PA_CONTEXT_READY:
        self->ready_ = true;
        self->last_error_.clear();
        pa_context_set_subscribe_callback(context, &AudioService::subscribe_callback, self);
        pa_context_subscribe(context, static_cast<pa_subscription_mask_t>(PA_SUBSCRIPTION_MASK_ALL),
                             nullptr, nullptr);
        self->refresh();
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        self->ready_ = false;
        self->last_error_ = pa_strerror(pa_context_errno(context));
        self->sinks_.clear();
        self->sources_.clear();
        self->streams_.clear();
        self->notify_changed();
        break;
    default:
        break;
    }
}

void AudioService::subscribe_callback(pa_context*, pa_subscription_event_type_t, std::uint32_t,
                                      void* data) {
    static_cast<AudioService*>(data)->refresh();
}

void AudioService::refresh() {
    if (!ready_ || context_ == nullptr || refreshing_) {
        return;
    }
    refreshing_ = true;
    pending_callbacks_ = 4;
    sinks_.clear();
    sources_.clear();
    streams_.clear();
    pa_context_get_server_info(context_, &AudioService::server_info_callback, this);
    pa_context_get_sink_info_list(context_, &AudioService::sink_info_callback, this);
    pa_context_get_source_info_list(context_, &AudioService::source_info_callback, this);
    pa_context_get_sink_input_info_list(context_, &AudioService::stream_info_callback, this);
}

void AudioService::finish_refresh() {
    if (pending_callbacks_ > 0) {
        return;
    }
    refreshing_ = false;
    for (auto& sink : sinks_) {
        sink.is_default = sink.name == default_sink_;
    }
    for (auto& source : sources_) {
        source.is_default = source.name == default_source_;
    }
    notify_changed();
}

void AudioService::notify_changed() {
    if (on_changed) {
        on_changed();
    }
}

void AudioService::server_info_callback(pa_context*, const pa_server_info* info, void* data) {
    auto* self = static_cast<AudioService*>(data);
    if (info != nullptr) {
        self->default_sink_ = info->default_sink_name != nullptr ? info->default_sink_name : "";
        self->default_source_ =
            info->default_source_name != nullptr ? info->default_source_name : "";
    }
    self->pending_callbacks_--;
    self->finish_refresh();
}

void AudioService::sink_info_callback(pa_context*, const pa_sink_info* info, int eol, void* data) {
    auto* self = static_cast<AudioService*>(data);
    if (eol == 0 && info != nullptr) {
        DeviceInfo device;
        device.index = info->index;
        device.name = info->name != nullptr ? info->name : "";
        device.description = info->description != nullptr ? info->description : "";
        device.monitor_source = info->monitor_source_name != nullptr ? info->monitor_source_name : "";
        device.volume = volume_percent(pa_cvolume_avg(&info->volume));
        device.muted = info->mute != 0;
        self->sinks_.push_back(device);
    }
    if (eol > 0) {
        self->pending_callbacks_--;
        self->finish_refresh();
    }
}

void AudioService::source_info_callback(pa_context*, const pa_source_info* info, int eol, void* data) {
    auto* self = static_cast<AudioService*>(data);
    if (eol == 0 && info != nullptr) {
        if (info->monitor_of_sink != PA_INVALID_INDEX) {
            return;
        }
        DeviceInfo device;
        device.index = info->index;
        device.name = info->name != nullptr ? info->name : "";
        device.description = info->description != nullptr ? info->description : "";
        device.volume = volume_percent(pa_cvolume_avg(&info->volume));
        device.muted = info->mute != 0;
        self->sources_.push_back(device);
    }
    if (eol > 0) {
        self->pending_callbacks_--;
        self->finish_refresh();
    }
}

void AudioService::stream_info_callback(pa_context*, const pa_sink_input_info* info, int eol,
                                        void* data) {
    auto* self = static_cast<AudioService*>(data);
    if (eol == 0 && info != nullptr) {
        StreamInfo stream;
        stream.index = info->index;
        stream.sink_index = info->sink;
        stream.application = prop(info->proplist, "application.name");
        if (stream.application.empty()) {
            stream.application = prop(info->proplist, "application.process.binary");
        }
        stream.media_name = prop(info->proplist, "media.name");
        stream.volume = volume_percent(pa_cvolume_avg(&info->volume));
        stream.muted = info->mute != 0;
        self->streams_.push_back(stream);
    }
    if (eol > 0) {
        self->pending_callbacks_--;
        self->finish_refresh();
    }
}

double AudioService::output_volume() const {
    for (const auto& sink : sinks_) {
        if (sink.is_default) {
            return sink.volume;
        }
    }
    if (!sinks_.empty()) {
        return sinks_.front().volume;
    }
    return 0.0;
}

bool AudioService::output_muted() const {
    for (const auto& sink : sinks_) {
        if (sink.is_default) {
            return sink.muted;
        }
    }
    return !sinks_.empty() && sinks_.front().muted;
}

void AudioService::set_output_volume(double percent) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    if (default_sink_.empty()) {
        return;
    }
    pa_cvolume volume;
    pa_cvolume_set(&volume, 2, percent_volume(percent));
    pa_context_set_sink_volume_by_name(context_, default_sink_.c_str(), &volume, nullptr, nullptr);
}

void AudioService::adjust_output_volume(double delta) {
    set_output_volume(output_volume() + delta);
}

void AudioService::set_output_mute(bool muted) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    if (default_sink_.empty()) {
        return;
    }
    pa_context_set_sink_mute_by_name(context_, default_sink_.c_str(), muted ? 1 : 0, nullptr, nullptr);
}

void AudioService::toggle_output_mute() {
    set_output_mute(!output_muted());
}

void AudioService::set_default_sink(const std::string& name) {
    if (!ready_ || context_ == nullptr || name.empty()) {
        return;
    }
    pa_context_set_default_sink(context_, name.c_str(), nullptr, nullptr);
}

void AudioService::set_default_source(const std::string& name) {
    if (!ready_ || context_ == nullptr || name.empty()) {
        return;
    }
    pa_context_set_default_source(context_, name.c_str(), nullptr, nullptr);
}

void AudioService::set_sink_volume(std::uint32_t index, double percent) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_cvolume volume;
    pa_cvolume_set(&volume, 2, percent_volume(percent));
    pa_context_set_sink_volume_by_index(context_, index, &volume, nullptr, nullptr);
}

void AudioService::set_sink_mute(std::uint32_t index, bool muted) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_context_set_sink_mute_by_index(context_, index, muted ? 1 : 0, nullptr, nullptr);
}

void AudioService::set_source_volume(std::uint32_t index, double percent) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_cvolume volume;
    pa_cvolume_set(&volume, 1, percent_volume(percent));
    pa_context_set_source_volume_by_index(context_, index, &volume, nullptr, nullptr);
}

void AudioService::set_source_mute(std::uint32_t index, bool muted) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_context_set_source_mute_by_index(context_, index, muted ? 1 : 0, nullptr, nullptr);
}

void AudioService::set_stream_volume(std::uint32_t index, double percent) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_cvolume volume;
    pa_cvolume_set(&volume, 2, percent_volume(percent));
    pa_context_set_sink_input_volume(context_, index, &volume, nullptr, nullptr);
}

void AudioService::set_stream_mute(std::uint32_t index, bool muted) {
    if (!ready_ || context_ == nullptr) {
        return;
    }
    pa_context_set_sink_input_mute(context_, index, muted ? 1 : 0, nullptr, nullptr);
}

} // namespace desktop::audio
