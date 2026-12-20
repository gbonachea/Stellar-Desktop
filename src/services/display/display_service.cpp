#include "display_service.hpp"

#include "desktop/common/geometry.hpp"
#include "desktop/common/log.hpp"

#include <gdk/gdkx.h>

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <algorithm>
#include <map>

namespace desktop::display {

namespace {

Display* display() {
    GdkDisplay* gdk_display = gdk_display_get_default();
    return gdk_display != nullptr ? GDK_DISPLAY_XDISPLAY(gdk_display) : nullptr;
}

Window root_window(Display* dpy) {
    return DefaultRootWindow(dpy);
}

struct Resources {
    XRRScreenResources* value{nullptr};
    ~Resources() {
        if (value != nullptr) {
            XRRFreeScreenResources(value);
        }
    }
};

struct Output {
    XRROutputInfo* value{nullptr};
    ~Output() {
        if (value != nullptr) {
            XRRFreeOutputInfo(value);
        }
    }
};

struct Crtc {
    XRRCrtcInfo* value{nullptr};
    ~Crtc() {
        if (value != nullptr) {
            XRRFreeCrtcInfo(value);
        }
    }
};

double refresh_rate(const XRRModeInfo& mode) {
    if (mode.hTotal == 0 || mode.vTotal == 0) {
        return 0.0;
    }
    return static_cast<double>(mode.dotClock) / (static_cast<double>(mode.hTotal) *
                                                 static_cast<double>(mode.vTotal));
}

ModeInfo find_mode(XRRScreenResources* resources, RRMode id) {
    ModeInfo info;
    info.id = id;
    for (int i = 0; i < resources->nmode; ++i) {
        if (resources->modes[i].id == id) {
            info.width = static_cast<int>(resources->modes[i].width);
            info.height = static_cast<int>(resources->modes[i].height);
            info.refresh = refresh_rate(resources->modes[i]);
            break;
        }
    }
    return info;
}

} // namespace

DisplayService::DisplayService() = default;

bool DisplayService::available() const {
    Display* dpy = display();
    if (dpy == nullptr) {
        return false;
    }
    int event_base = 0;
    int error_base = 0;
    return XRRQueryExtension(dpy, &event_base, &error_base) != 0;
}

std::vector<OutputInfo> DisplayService::read_outputs() const {
    std::vector<OutputInfo> result;
    Display* dpy = display();
    if (dpy == nullptr) {
        return result;
    }
    Resources resources;
    resources.value = XRRGetScreenResourcesCurrent(dpy, root_window(dpy));
    if (resources.value == nullptr) {
        return result;
    }
    const RROutput primary = XRRGetOutputPrimary(dpy, root_window(dpy));
    for (int i = 0; i < resources.value->noutput; ++i) {
        Output output;
        output.value = XRRGetOutputInfo(dpy, resources.value, resources.value->outputs[i]);
        if (output.value == nullptr) {
            continue;
        }
        OutputInfo info;
        info.name = output.value->name != nullptr ? output.value->name : "";
        info.connected = output.value->connection == RR_Connected;
        info.crtc = output.value->crtc;
        info.primary = resources.value->outputs[i] == primary;
        for (int m = 0; m < output.value->nmode; ++m) {
            const ModeInfo mode = find_mode(resources.value, output.value->modes[m]);
            if (mode.width > 0) {
                info.modes.push_back(mode);
            }
        }
        std::sort(info.modes.begin(), info.modes.end(), [](const ModeInfo& a, const ModeInfo& b) {
            if (a.width != b.width) {
                return a.width > b.width;
            }
            if (a.height != b.height) {
                return a.height > b.height;
            }
            return a.refresh > b.refresh;
        });
        if (output.value->crtc != None) {
            Crtc crtc;
            crtc.value = XRRGetCrtcInfo(dpy, resources.value, output.value->crtc);
            if (crtc.value != nullptr) {
                info.enabled = true;
                info.x = crtc.value->x;
                info.y = crtc.value->y;
                info.rotation = static_cast<int>(crtc.value->rotation);
                info.current = find_mode(resources.value, crtc.value->mode);
            }
        }
        if (info.enabled && info.current.id == 0 && !info.modes.empty()) {
            info.current = info.modes.front();
        }
        result.push_back(info);
    }
    return result;
}

std::vector<OutputInfo> DisplayService::outputs() const {
    return read_outputs();
}

std::vector<OutputConfig> DisplayService::snapshot() const {
    std::vector<OutputConfig> config;
    for (const auto& output : read_outputs()) {
        OutputConfig item;
        item.name = output.name;
        item.enabled = output.enabled;
        item.mode_id = output.current.id;
        item.x = output.x;
        item.y = output.y;
        item.rotation = output.rotation;
        item.primary = output.primary;
        config.push_back(item);
    }
    return config;
}

bool DisplayService::apply(const std::vector<OutputConfig>& config, std::string& error) {
    Display* dpy = display();
    if (dpy == nullptr) {
        error = "No hay conexión X11";
        return false;
    }
    Resources resources;
    resources.value = XRRGetScreenResources(dpy, root_window(dpy));
    if (resources.value == nullptr) {
        error = "XRandR no está disponible";
        return false;
    }

    std::map<std::string, OutputConfig> requested;
    for (const auto& item : config) {
        requested[item.name] = item;
    }

    std::vector<RROutput> outputs;
    for (int i = 0; i < resources.value->noutput; ++i) {
        outputs.push_back(resources.value->outputs[i]);
    }

    // Disable outputs first so their CRTCs can be reused by enabled outputs.
    for (const auto& item : config) {
        if (item.enabled) {
            continue;
        }
        for (int i = 0; i < resources.value->noutput; ++i) {
            Output output;
            output.value = XRRGetOutputInfo(dpy, resources.value, resources.value->outputs[i]);
            if (output.value == nullptr || output.value->name == nullptr ||
                item.name != output.value->name) {
                continue;
            }
            if (output.value->crtc != None) {
                XRRSetCrtcConfig(dpy, resources.value, output.value->crtc, CurrentTime, 0, 0,
                                 None, RR_Rotate_0, nullptr, 0);
            }
        }
    }

    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    bool have_bounds = false;

    for (const auto& item : config) {
        if (!item.enabled) {
            continue;
        }
        for (int i = 0; i < resources.value->noutput; ++i) {
            Output output;
            output.value = XRRGetOutputInfo(dpy, resources.value, resources.value->outputs[i]);
            if (output.value == nullptr || output.value->name == nullptr ||
                item.name != output.value->name) {
                continue;
            }
            RRMode mode = static_cast<RRMode>(item.mode_id);
            if (mode == None && output.value->nmode > 0) {
                mode = output.value->modes[0];
            }
            RRCrtc crtc = output.value->crtc;
            if (crtc == None) {
                for (int c = 0; c < resources.value->ncrtc; ++c) {
                    bool used = false;
                    for (int o = 0; o < resources.value->noutput; ++o) {
                        Output other;
                        other.value = XRRGetOutputInfo(dpy, resources.value,
                                                       resources.value->outputs[o]);
                        if (other.value != nullptr && other.value->crtc == resources.value->crtcs[c]) {
                            const OutputConfig* other_config = nullptr;
                            auto found = requested.find(other.value->name != nullptr
                                                            ? other.value->name
                                                            : "");
                            if (found != requested.end()) {
                                other_config = &found->second;
                            }
                            if (other_config == nullptr || other_config->enabled) {
                                used = true;
                            }
                        }
                    }
                    if (!used) {
                        crtc = resources.value->crtcs[c];
                        break;
                    }
                }
            }
            if (crtc == None) {
                error = "No hay un CRTC libre para " + item.name;
                return false;
            }
            RROutput output_id = resources.value->outputs[i];
            const Rotation rotation = item.rotation != 0 ? static_cast<Rotation>(item.rotation)
                                                          : RR_Rotate_0;
            const Status status = XRRSetCrtcConfig(dpy, resources.value, crtc, CurrentTime, item.x,
                                                   item.y, mode, rotation, &output_id, 1);
            if (status != RRSetConfigSuccess) {
                error = "XRandR rechazó la configuración de " + item.name;
                return false;
            }
            if (item.primary) {
                XRRSetOutputPrimary(dpy, root_window(dpy), output_id);
            }
            const ModeInfo info = find_mode(resources.value, mode);
            if (info.width > 0) {
                const int output_right = item.x + info.width;
                const int output_bottom = item.y + info.height;
                if (!have_bounds) {
                    left = item.x;
                    top = item.y;
                    right = output_right;
                    bottom = output_bottom;
                    have_bounds = true;
                } else {
                    left = std::min(left, item.x);
                    top = std::min(top, item.y);
                    right = std::max(right, output_right);
                    bottom = std::max(bottom, output_bottom);
                }
            }
        }
    }

    if (have_bounds) {
        XRRSetScreenSize(dpy, root_window(dpy), right - left, bottom - top, 0, 0);
    }
    XSync(dpy, False);
    log::info("Configuración de pantalla aplicada");
    return true;
}

} // namespace desktop::display
