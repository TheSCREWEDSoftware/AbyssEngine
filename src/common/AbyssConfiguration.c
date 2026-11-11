#include "AbyssConfiguration.h"
#include "Logging.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <strings.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

typedef struct AbyssConfiguration {
    char  *base_path;
    char  *config_folder; // where abyss.ini lives; user data (maps) goes here too
    char  *ini_path;      // abyss.ini itself
    char  *locale;
    char  *data_folder; // loose files that come before the MPQs ("" none)
    char **mpqs;
    int    num_mpqs;
    bool   skip_intro_movies;
    struct {
        char *scale_quality;
        float initial_scale;
        bool  fullscreen;
        int   window_width; // 0 = use initial_scale
        int   window_height;
        int   frame_rate; // frames drawn a second at most (0 = no limit); 25 = the game's own
        int   brightness; // 0..100, 50 = the game's picture
        int   contrast;
        int   gamma;
        bool  modern_panel; // the control panel: Original (the game's) or Modern
    } graphics;
    struct {
        int  mouse_speed_x; // percent (100 = as the system moves it)
        int  mouse_speed_y;
        bool match_axes;  // one speed for both
        int  wheel_speed; // percent of the wheel's steps
        bool pad_cursor;  // a controller in the menus: the stick moves the pointer (false: console-style focus)
        int  pad_pointer; // percent: how fast a stick moves the pointer
    } input;
    struct {
        char lobby[128];        // the lobby server ("host" or "host:port"), for Multiplayer › Browse › Online
        char last_address[128]; // what was typed into Direct IP last
        int  color;             // how other players see us (NetColor)
        bool show_names;        // names over the other players
        bool show_circles;      // circles under them
    } network;
    struct {
        float master_volume;
        float music_volume;
        float sfx_volume;
        float ui_volume;
        float speech_volume; // NPCs, quests (used once speech plays)
    } audio;
} AbyssConfiguration;

void AbyssConfiguration__SetSaneDefaults(void);
void AbyssConfiguration_SetValue(const char *category, const char *key, const char *value);

struct AbyssConfiguration abyss_configuration;
bool                      added_mpq = false;

static const char *default_mpqs[] = {"Patch_D2.mpq", "d2exp.MPQ",   "d2xmusic.MPQ", "d2xtalk.MPQ",
                                     "d2xvideo.MPQ", "d2data.MPQ",  "d2char.MPQ",   "d2music.MPQ",
                                     "d2sfx.MPQ",    "d2video.MPQ", "d2speech.MPQ", NULL};

#define MAX_LINE_LEN       4096
#define IS_STR_EQUAL(X, Y) (strcmp(X, Y) == 0)

// Replaces a string setting with a copy of value. The copy is made before the old string is freed, so value may
// point into the old one (setting it to what it already is)
static void Config__SetString(char **field, const char *value) {
    const size_t length = value != NULL ? strlen(value) : 0;
    char        *copy   = malloc(length + 1);
    if (copy == NULL) {
        LOG_FATAL("Failed to allocate memory.");
        return;
    }
    if (length > 0) {
        memcpy(copy, value, length);
    }
    copy[length] = '\0';
    free(*field);
    *field = copy;
}
#define SET_PARAM_STR(X, Y) Config__SetString(&(X), (Y))

static const char *valid_categories[] = {"general", "mpqs", "graphics", "audio", "input", "network", NULL};

char *trim_str(char *str) {
    size_t       len   = strlen(str);
    const size_t index = strcspn(str, "\r\n");

    if (index < len) {
        str[index] = '\0';
    }

    char *result = str;
    while (isspace(*result) || *result == '\t') {
        result++;
    }

    len       = strlen(result);
    char *end = result + len;

    while (end >= result && (isspace(*end) || *end == '\t')) {
        end--;
    }
    *(end + 1) = '\0';

    return result;
}

bool is_category(const char *str) {
    const size_t str_len = strlen(str);
    return (str_len >= 3) && (str[0] == '[') && (str[str_len - 1] == ']');
}

bool is_valid_category(const char *category) {
    for (int idx = 0; valid_categories[idx] != NULL; idx++) {
        if (strcmp(valid_categories[idx], category) != 0) {
            continue;
        }
        return true;
    }
    return false;
}

void extract_category(const char *str, char *out) {
    strcat(out, str + 1);
    out[strlen(str) - 2] = '\0';

    for (char *ch = out; *ch != '\0'; ch++) {
        *ch = (char)tolower(*ch);
    }
}

void extract_key_value(const char *str, char *key, char *value) {
    char *equal_ptr = strchr(str, '=');

    if (equal_ptr == NULL) {
        strcat(value, str);
        return;
    }

    *equal_ptr = '\0';
    strcat(key, str);

    const char *val_start = str + strlen(key) + 1;
    while (isspace(*val_start) || *val_start == '\t') {
        val_start++;
    }
    strcat(value, val_start);

    for (char *ch = key; *ch != '\0'; ch++) {
        if (isspace(*ch) || *ch == '\t') {
            *ch = '\0';
            break;
        }
        *ch = (char)tolower(*ch);
    }

    const size_t len = strlen(value);
    char        *end = value + len;
    while (end >= value && (isspace(*end) || *end == '\t')) {
        end--;
    }
    *(end + 1) = '\0';
}

void AbyssConfiguration_SetValue(const char *category, const char *key, const char *value) {
    if (IS_STR_EQUAL(category, "general")) {
        if (IS_STR_EQUAL(key, "basepath")) {
            if (strlen(abyss_configuration.base_path) != 0) {
                memset(abyss_configuration.base_path, 0, sizeof(char) * strlen(abyss_configuration.base_path));
            }
            SET_PARAM_STR(abyss_configuration.base_path, value);
            // "C:\Program Files (x86)\Diablo II" with the quotes: without them
            const size_t base_len = strlen(abyss_configuration.base_path);
            if (base_len >= 2 && abyss_configuration.base_path[0] == '"' &&
                abyss_configuration.base_path[base_len - 1] == '"') {
                memmove(abyss_configuration.base_path, abyss_configuration.base_path + 1, base_len - 2);
                abyss_configuration.base_path[base_len - 2] = '\0';
            }
            LOG_DEBUG("Setting base path to '%s'", abyss_configuration.base_path);
        } else if (IS_STR_EQUAL(key, "datafolder")) {
            SET_PARAM_STR(abyss_configuration.data_folder, value);
            const size_t len = strlen(abyss_configuration.data_folder);
            if (len >= 2 && abyss_configuration.data_folder[0] == '"' &&
                abyss_configuration.data_folder[len - 1] == '"') {
                memmove(abyss_configuration.data_folder, abyss_configuration.data_folder + 1, len - 2);
                abyss_configuration.data_folder[len - 2] = '\0';
            }
        } else if (IS_STR_EQUAL(key, "locale")) {
            if (strlen(abyss_configuration.locale) != 0) {
                memset(abyss_configuration.locale, 0, sizeof(char) * strlen(abyss_configuration.locale));
            }
            SET_PARAM_STR(abyss_configuration.locale, value);
            LOG_DEBUG("Setting locale to '%s'", abyss_configuration.locale);
        } else if (IS_STR_EQUAL(key, "skipintromovies")) {
            if (IS_STR_EQUAL(value, "true")) {
                abyss_configuration.skip_intro_movies = true;
            } else if (IS_STR_EQUAL(value, "false")) {
                abyss_configuration.skip_intro_movies = false;
            } else {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting skip intro movies to '%s'", abyss_configuration.skip_intro_movies ? "true" : "false");
        } else {
            LOG_FATAL("Invalid key '%s' in the configuration file!", key);
        }
    } else if (IS_STR_EQUAL(category, "graphics")) {
        if (IS_STR_EQUAL(key, "scalequality")) {
            SET_PARAM_STR(abyss_configuration.graphics.scale_quality, value);
            LOG_DEBUG("Setting scale quality to '%s'", abyss_configuration.graphics.scale_quality);
        } else if (IS_STR_EQUAL(key, "initialscale")) {
            abyss_configuration.graphics.initial_scale = strtof(value, NULL);
            if (abyss_configuration.graphics.initial_scale <= 0.0f) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting initial scale to '%f'", abyss_configuration.graphics.initial_scale);
        } else if (IS_STR_EQUAL(key, "resolution")) {
            // Window size: a preset (720p, 1080p, 1440p/2k, 2160p/4k) or WIDTHxHEIGHT
            static const struct {
                const char *name;
                int         width;
                int         height;
            } presets[] = {
                {"720p",  1280, 720 },
                {"1080p", 1920, 1080},
                {"1440p", 2560, 1440},
                {"2k",    2560, 1440},
                {"2160p", 3840, 2160},
                {"4k",    3840, 2160}
            };
            int width = 0, height = 0;
            for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); i++) {
                if (IS_STR_EQUAL(value, presets[i].name)) {
                    width  = presets[i].width;
                    height = presets[i].height;
                }
            }
            if (width == 0 && sscanf(value, "%dx%d", &width, &height) != 2) {
                width = 0;
            }
            if (width < 320 || height < 240) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            abyss_configuration.graphics.window_width  = width;
            abyss_configuration.graphics.window_height = height;
            LOG_DEBUG("Setting resolution to %dx%d", width, height);
        } else if (IS_STR_EQUAL(key, "framerate")) {
            abyss_configuration.graphics.frame_rate =
                IS_STR_EQUAL(value, "unlimited")
                    ? 0
                    : ((IS_STR_EQUAL(value, "classic") || IS_STR_EQUAL(value, "original")) ? 25 : atoi(value));
        } else if (IS_STR_EQUAL(key, "brightness") || IS_STR_EQUAL(key, "contrast") || IS_STR_EQUAL(key, "gamma")) {
            int v                                                                    = atoi(value);
            v                                                                        = v < 0 ? 0 : (v > 100 ? 100 : v);
            *(IS_STR_EQUAL(key, "brightness") ? &abyss_configuration.graphics.brightness
              : IS_STR_EQUAL(key, "contrast") ? &abyss_configuration.graphics.contrast
                                              : &abyss_configuration.graphics.gamma) = v;
        } else if (IS_STR_EQUAL(key, "controlpanel")) {
            abyss_configuration.graphics.modern_panel = value[0] == 'M' || value[0] == 'm'; // "Modern"
        } else if (IS_STR_EQUAL(key, "fullscreen")) {
            if (IS_STR_EQUAL(value, "true")) {
                abyss_configuration.graphics.fullscreen = true;
            } else if (IS_STR_EQUAL(value, "false")) {
                abyss_configuration.graphics.fullscreen = false;
            } else {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting fullscreen to '%s'", abyss_configuration.graphics.fullscreen ? "true" : "false");
        } else {
            LOG_FATAL("Invalid key '%s' in the configuration file!", key);
        }
    } else if (IS_STR_EQUAL(category, "audio")) {
        if (IS_STR_EQUAL(key, "mastervolume")) {
            abyss_configuration.audio.master_volume = strtof(value, NULL);
            if (abyss_configuration.audio.master_volume < 0.0f || abyss_configuration.audio.master_volume > 1.0f) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting master volume to '%f'", abyss_configuration.audio.master_volume);
        } else if (IS_STR_EQUAL(key, "musicvolume")) {
            abyss_configuration.audio.music_volume = strtof(value, NULL);
            if (abyss_configuration.audio.music_volume < 0.0f || abyss_configuration.audio.music_volume > 1.0f) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting music volume to '%f'", abyss_configuration.audio.music_volume);
        } else if (IS_STR_EQUAL(key, "sfxvolume")) {
            abyss_configuration.audio.sfx_volume = strtof(value, NULL);
            if (abyss_configuration.audio.sfx_volume < 0.0f || abyss_configuration.audio.sfx_volume > 1.0f) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting sfx volume to '%f'", abyss_configuration.audio.sfx_volume);
        } else if (IS_STR_EQUAL(key, "speechvolume")) {
            const float volume                      = strtof(value, NULL);
            abyss_configuration.audio.speech_volume = volume < 0.0f ? 0.0f : (volume > 1.0f ? 1.0f : volume);
        } else if (IS_STR_EQUAL(key, "uivolume")) {
            abyss_configuration.audio.ui_volume = strtof(value, NULL);
            if (abyss_configuration.audio.ui_volume < 0.0f || abyss_configuration.audio.ui_volume > 1.0f) {
                LOG_FATAL("Invalid value '%s' for key '%s' in the configuration file!", value, key);
            }
            LOG_DEBUG("Setting ui volume to '%f'", abyss_configuration.audio.ui_volume);
        } else {
            LOG_FATAL("Invalid key '%s' in the configuration file!", key);
        }
    } else if (IS_STR_EQUAL(category, "network")) {
        if (IS_STR_EQUAL(key, "lobby")) {
            snprintf(abyss_configuration.network.lobby, sizeof(abyss_configuration.network.lobby), "%.127s", value);
        } else if (IS_STR_EQUAL(key, "color") || IS_STR_EQUAL(key, "colour")) {
            abyss_configuration.network.color = atoi(value) < 0 ? 0 : atoi(value);
        } else if (IS_STR_EQUAL(key, "shownames")) {
            abyss_configuration.network.show_names = IS_STR_EQUAL(value, "true");
        } else if (IS_STR_EQUAL(key, "showcircles")) {
            abyss_configuration.network.show_circles = IS_STR_EQUAL(value, "true");
        } else if (IS_STR_EQUAL(key, "lastaddress")) {
            snprintf(abyss_configuration.network.last_address, sizeof(abyss_configuration.network.last_address),
                     "%.127s", value);
        }
    } else if (IS_STR_EQUAL(category, "input")) {
        int v = atoi(value);
        v     = v < 10 ? 10 : (v > 400 ? 400 : v);
        if (IS_STR_EQUAL(key, "mousespeedx")) {
            abyss_configuration.input.mouse_speed_x = v;
        } else if (IS_STR_EQUAL(key, "mousespeedy")) {
            abyss_configuration.input.mouse_speed_y = v;
        } else if (IS_STR_EQUAL(key, "matchaxes")) {
            abyss_configuration.input.match_axes = IS_STR_EQUAL(value, "true");
        } else if (IS_STR_EQUAL(key, "wheelspeed")) {
            abyss_configuration.input.wheel_speed = v;
        } else if (IS_STR_EQUAL(key, "padmenus")) {
            abyss_configuration.input.pad_cursor = strcasecmp(value, "cursor") == 0; // (any case)
        } else if (IS_STR_EQUAL(key, "padpointerspeed")) {
            abyss_configuration.input.pad_pointer = v;
        }
    } else if (IS_STR_EQUAL(category, "mpqs")) {
        if (strlen(key) != 0) {
            LOG_FATAL("Key/Value pair for '%s' not allowed in the MPQ "
                      "category in the configuration file!",
                      key);
        }

        if (!added_mpq) {
            added_mpq = true;
            for (int i = 0; i < abyss_configuration.num_mpqs; i++) {
                free(abyss_configuration.mpqs[i]);
            }
            free(abyss_configuration.mpqs);
            abyss_configuration.num_mpqs = 0;
            abyss_configuration.mpqs     = calloc(0, sizeof(char *));
        }

        AbyssConfiguration_AddMpq(value);
    } else if (strlen(category) == 0) {
        LOG_FATAL("Invalid key '%s' outside of a category in the configuration file!", key);
    } else {
        LOG_FATAL("Invalid category '%s' in the configuration file!", category);
    }
}

void AbyssConfiguration_LoadSingleton(const char *file_path) {
    memset(&abyss_configuration, 0, sizeof(struct AbyssConfiguration));
    abyss_configuration.mpqs     = calloc(0, sizeof(char *));
    abyss_configuration.num_mpqs = 0;

    AbyssConfiguration__SetSaneDefaults();

    abyss_configuration.ini_path      = strdup(file_path);
    abyss_configuration.config_folder = strdup(file_path);
    if (abyss_configuration.config_folder == NULL) {
        LOG_FATAL("Failed to allocate memory.");
    }
    char *separator = strrchr(abyss_configuration.config_folder, '/');
    char *backslash = strrchr(abyss_configuration.config_folder, '\\');
    if (backslash != NULL && (separator == NULL || backslash > separator)) {
        separator = backslash;
    }
    if (separator != NULL) {
        separator[0] = '\0';
    } else {
        strcpy(abyss_configuration.config_folder, ".");
    }

    char category[MAX_LINE_LEN];
    char key[MAX_LINE_LEN];
    char value[MAX_LINE_LEN];

    memset(category, 0, sizeof(char) * MAX_LINE_LEN);
    memset(key, 0, sizeof(char) * MAX_LINE_LEN);
    memset(value, 0, sizeof(char) * MAX_LINE_LEN);

    FILE *ini_file = fopen(file_path, "r");
    if (ini_file == NULL) {
        LOG_FATAL("Could not find file '%s'!", file_path);
    }

    while (true) {
        char line[MAX_LINE_LEN];
        memset(line, 0, sizeof(char) * MAX_LINE_LEN);
        if (fgets(line, MAX_LINE_LEN, ini_file) == NULL) {
            break;
        }

        char *comment_ptr = strchr(line, '#');
        if (comment_ptr != NULL) {
            *comment_ptr = '\0';
        }

        const char *trimmed_line = trim_str(line);

        if (strlen(trimmed_line) == 0) {
            continue;
        }

        if (is_category(trimmed_line)) {
            memset(category, 0, sizeof(char) * MAX_LINE_LEN);
            extract_category(trimmed_line, category);
            if (!is_valid_category(category)) {
                LOG_FATAL("Invalid category '%s' in '%s'!", category, file_path);
            }
            continue;
        }

        memset(key, 0, sizeof(char) * MAX_LINE_LEN);
        memset(value, 0, sizeof(char) * MAX_LINE_LEN);
        extract_key_value(trimmed_line, key, value);

        if ((strlen(key) == 0) && (strlen(value) == 0)) {
            continue;
        }

        AbyssConfiguration_SetValue(category, key, value);
    }

    fclose(ini_file);
}

void AbyssConfiguration_DestroySingleton(void) {
    // Each pointer is cleared as it's freed, so loading again afterwards starts clean (no freeing twice)
    free(abyss_configuration.base_path);
    abyss_configuration.base_path = NULL;
    free(abyss_configuration.config_folder);
    abyss_configuration.config_folder = NULL;
    free(abyss_configuration.ini_path);
    abyss_configuration.ini_path = NULL;
    free(abyss_configuration.locale);
    abyss_configuration.locale = NULL;
    free(abyss_configuration.data_folder);
    abyss_configuration.data_folder = NULL;
    free(abyss_configuration.graphics.scale_quality);
    abyss_configuration.graphics.scale_quality = NULL;

    for (int i = 0; i < abyss_configuration.num_mpqs; i++) {
        free(abyss_configuration.mpqs[i]);
    }

    free(abyss_configuration.mpqs);
    abyss_configuration.mpqs     = NULL;
    abyss_configuration.num_mpqs = 0;
}

void AbyssConfiguration_AddMpq(const char *mpq_file) {
    abyss_configuration.num_mpqs++;

    abyss_configuration.mpqs = realloc(abyss_configuration.mpqs, abyss_configuration.num_mpqs * sizeof(char *));
    FAIL_IF_NULL(abyss_configuration.mpqs);

    abyss_configuration.mpqs[abyss_configuration.num_mpqs - 1] = malloc(sizeof(char) * MAX_LINE_LEN);
    FAIL_IF_NULL(abyss_configuration.mpqs[abyss_configuration.num_mpqs - 1]);

    // Just the name: joined to BasePath when it's asked for, so BasePath can come before or after [MPQs] in the file
    snprintf(abyss_configuration.mpqs[abyss_configuration.num_mpqs - 1], MAX_LINE_LEN, "%s", mpq_file);
}
const char *AbyssConfiguration_GetLocale(void) { return abyss_configuration.locale; }
const char *AbyssConfiguration_GetDataFolder(void) {
    return abyss_configuration.data_folder != NULL ? abyss_configuration.data_folder : "";
}

size_t AbyssConfiguration_GetMpqCount(void) { return abyss_configuration.num_mpqs; }

const char *AbyssConfiguration_GetBasePath(void) {
    return abyss_configuration.base_path != NULL ? abyss_configuration.base_path : "";
}

const char *AbyssConfiguration_GetIniPath(void) {
    return abyss_configuration.ini_path != NULL ? abyss_configuration.ini_path : "abyss.ini";
}

// BasePath + the MPQ's name, with a slash between them whether or not BasePath ends with one (an MPQ given as a full
// path is used as it is). Good until the next call.
const char *AbyssConfiguration_GetMpqFileName(size_t index) {
    static char path[MAX_LINE_LEN * 2];
    const char *name = abyss_configuration.mpqs[index];
    const char *base = abyss_configuration.base_path != NULL ? abyss_configuration.base_path : "";
    const bool  absolute =
        name[0] == '/' || name[0] == '\\' || (isalpha((unsigned char)name[0]) && name[1] == ':'); // "C:\..."
    const size_t base_len = strlen(base);
    if (absolute || base_len == 0) {
        snprintf(path, sizeof(path), "%s", name);
    } else if (base[base_len - 1] == '/' || base[base_len - 1] == '\\') {
        snprintf(path, sizeof(path), "%s%s", base, name);
    } else {
#ifdef _WIN32
        snprintf(path, sizeof(path), "%s\\%s", base, name);
#else
        snprintf(path, sizeof(path), "%s/%s", base, name);
#endif
    }
    return path;
}

float AbyssConfiguration_GetInitialScale(void) { return abyss_configuration.graphics.initial_scale; }

void AbyssConfiguration_GetWindowSize(int *width, int *height) {
    if (abyss_configuration.graphics.window_width > 0) {
        *width  = abyss_configuration.graphics.window_width;
        *height = abyss_configuration.graphics.window_height;
    } else {
        *width  = (int)(800.0f * abyss_configuration.graphics.initial_scale);
        *height = (int)(600.0f * abyss_configuration.graphics.initial_scale);
    }
}

const char *AbyssConfiguration_GetScaleQuality(void) { return abyss_configuration.graphics.scale_quality; }

bool AbyssConfiguration_GetFullScreen(void) { return abyss_configuration.graphics.fullscreen; }

void AbyssConfiguration_SetFullScreen(const bool fullscreen) { abyss_configuration.graphics.fullscreen = fullscreen; }

float AbyssConfiguration_GetMasterVolume(void) { return abyss_configuration.audio.master_volume; }

float AbyssConfiguration_GetMusicVolume(void) { return abyss_configuration.audio.music_volume; }

float AbyssConfiguration_GetSfxVolume(void) { return abyss_configuration.audio.sfx_volume; }

float AbyssConfiguration_GetUiVolume(void) { return abyss_configuration.audio.ui_volume; }

float AbyssConfiguration_GetSpeechVolume(void) { return abyss_configuration.audio.speech_volume; }

void AbyssConfiguration_SetSpeechVolume(const float volume) { abyss_configuration.audio.speech_volume = volume; }

bool AbyssConfiguration_GetSkipIntroMovies(void) { return abyss_configuration.skip_intro_movies; }

void AbyssConfiguration__SetSaneDefaults(void) {
    char base_path[4096];
    memset(base_path, 0, sizeof(char) * 4096);
    if (getcwd(base_path, 4096) == NULL) {
        strcpy(base_path, ".");
    }
    SET_PARAM_STR(abyss_configuration.base_path, base_path);

    abyss_configuration.skip_intro_movies = false;

    added_mpq = false;
    for (const char **mpq_path = default_mpqs; *mpq_path != NULL; mpq_path++) {
        AbyssConfiguration_AddMpq(*mpq_path);
    }

    SET_PARAM_STR(abyss_configuration.graphics.scale_quality, "nearest");
    abyss_configuration.graphics.initial_scale = 1.0f;
    abyss_configuration.graphics.fullscreen    = false;
    abyss_configuration.graphics.frame_rate    = 60;
    abyss_configuration.graphics.brightness    = 50;
    abyss_configuration.graphics.contrast      = 50;
    abyss_configuration.graphics.gamma         = 50;
#ifdef ABYSS_DEFAULT_MODERN
    abyss_configuration.graphics.modern_panel = true; // CMake DEFAULT_STYLE = Modern
#endif
    abyss_configuration.input.mouse_speed_x  = 100;
    abyss_configuration.input.mouse_speed_y  = 100;
    abyss_configuration.input.match_axes     = true;
    abyss_configuration.input.wheel_speed    = 100;
    abyss_configuration.input.pad_cursor     = false; // console style
    abyss_configuration.input.pad_pointer    = 100;
    abyss_configuration.network.show_names   = true;
    abyss_configuration.network.show_circles = true;

    abyss_configuration.audio.master_volume = 0.8f;
    abyss_configuration.audio.music_volume  = 1.0f;
    abyss_configuration.audio.sfx_volume    = 1.0f;
    abyss_configuration.audio.ui_volume     = 1.0f;
    abyss_configuration.audio.speech_volume = 1.0f;

    SET_PARAM_STR(abyss_configuration.locale, "latin");
}

void AbyssConfiguration_SetWindowSize(const int width, const int height) {
    abyss_configuration.graphics.window_width  = width;
    abyss_configuration.graphics.window_height = height;
}

static bool playing_online = false;
void        AbyssConfiguration_SetOnline(const bool online) { playing_online = online; }
bool        AbyssConfiguration_IsOnline(void) { return playing_online; }

bool AbyssConfiguration_GetModernPanel(void) { return abyss_configuration.graphics.modern_panel; }
void AbyssConfiguration_SetModernPanel(const bool modern) { abyss_configuration.graphics.modern_panel = modern; }

int AbyssConfiguration_GetFrameRate(const bool multiplayer) {
    const int rate = abyss_configuration.graphics.frame_rate;
    return multiplayer && (rate == 0 || rate > 60) ? 60 : rate; // never above 60 with other players
}
void AbyssConfiguration_SetFrameRate(const int rate) { abyss_configuration.graphics.frame_rate = rate; }

void AbyssConfiguration_GetPicture(int *brightness, int *contrast, int *gamma) {
    *brightness = abyss_configuration.graphics.brightness;
    *contrast   = abyss_configuration.graphics.contrast;
    *gamma      = abyss_configuration.graphics.gamma;
}
void AbyssConfiguration_SetPicture(const int brightness, const int contrast, const int gamma) {
    abyss_configuration.graphics.brightness = brightness;
    abyss_configuration.graphics.contrast   = contrast;
    abyss_configuration.graphics.gamma      = gamma;
}

void AbyssConfiguration_GetMouse(int *speed_x, int *speed_y, bool *match_axes, int *wheel_speed) {
    *speed_x     = abyss_configuration.input.mouse_speed_x;
    *speed_y     = abyss_configuration.input.mouse_speed_y;
    *match_axes  = abyss_configuration.input.match_axes;
    *wheel_speed = abyss_configuration.input.wheel_speed;
}
void AbyssConfiguration_SetMouse(const int speed_x, const int speed_y, const bool match_axes, const int wheel_speed) {
    abyss_configuration.input.mouse_speed_x = speed_x;
    abyss_configuration.input.mouse_speed_y = match_axes ? speed_x : speed_y;
    abyss_configuration.input.match_axes    = match_axes;
    abyss_configuration.input.wheel_speed   = wheel_speed;
}

bool AbyssConfiguration_GetPadCursor(void) { return abyss_configuration.input.pad_cursor; }
int  AbyssConfiguration_GetPadPointerSpeed(void) { return abyss_configuration.input.pad_pointer; }
void AbyssConfiguration_SetPad(const bool cursor, const int pointer_speed) {
    abyss_configuration.input.pad_cursor  = cursor;
    abyss_configuration.input.pad_pointer = pointer_speed < 10 ? 10 : (pointer_speed > 400 ? 400 : pointer_speed);
}

const char *AbyssConfiguration_GetLobby(void) { return abyss_configuration.network.lobby; }
const char *AbyssConfiguration_GetLastAddress(void) { return abyss_configuration.network.last_address; }
void        AbyssConfiguration_SetLobby(const char *address) {
    snprintf(abyss_configuration.network.lobby, sizeof(abyss_configuration.network.lobby), "%s",
             address != NULL ? address : "");
}
int  AbyssConfiguration_GetPlayerColor(void) { return abyss_configuration.network.color; }
void AbyssConfiguration_SetPlayerColor(const int color) { abyss_configuration.network.color = color < 0 ? 0 : color; }
void AbyssConfiguration_GetPlayerMarkers(bool *names, bool *circles) {
    *names   = abyss_configuration.network.show_names;
    *circles = abyss_configuration.network.show_circles;
}
void AbyssConfiguration_SetPlayerMarkers(const bool names, const bool circles) {
    abyss_configuration.network.show_names   = names;
    abyss_configuration.network.show_circles = circles;
}
void AbyssConfiguration_SetLastAddress(const char *address) {
    snprintf(abyss_configuration.network.last_address, sizeof(abyss_configuration.network.last_address), "%s",
             address != NULL ? address : "");
}

void AbyssConfiguration_SetScaleQuality(const char *quality) {
    SET_PARAM_STR(abyss_configuration.graphics.scale_quality, quality);
}

void AbyssConfiguration_SetVolumes(const float master, const float music, const float sfx, const float ui) {
    abyss_configuration.audio.master_volume = master;
    abyss_configuration.audio.music_volume  = music;
    abyss_configuration.audio.sfx_volume    = sfx;
    abyss_configuration.audio.ui_volume     = ui;
}

// The settings the Options screen changes, as abyss.ini lines
typedef struct SavedSetting {
    const char *section; // lower case
    const char *key;     // as written
    char        value[64];
    bool        commented; // written as a comment (Resolution when the window follows InitialScale)
    bool        written;
} SavedSetting;

static bool AbyssConfiguration__SameWord(const char *a, const char *b) {
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
    }
    return *a == *b;
}

bool AbyssConfiguration_Save(void) {
    SavedSetting settings[] = {
        {"graphics", "ScaleQuality",    "", false, false},
        {"graphics", "FullScreen",      "", false, false},
        {"graphics", "Resolution",      "", false, false},
        {"audio",    "MasterVolume",    "", false, false},
        {"audio",    "MusicVolume",     "", false, false},
        {"audio",    "SfxVolume",       "", false, false},
        {"audio",    "UIVolume",        "", false, false},
        {"audio",    "SpeechVolume",    "", false, false},
        {"graphics", "FrameRate",       "", false, false},
        {"graphics", "Brightness",      "", false, false},
        {"graphics", "Contrast",        "", false, false},
        {"graphics", "Gamma",           "", false, false},
        {"input",    "MouseSpeedX",     "", false, false},
        {"input",    "MouseSpeedY",     "", false, false},
        {"input",    "MatchAxes",       "", false, false},
        {"input",    "WheelSpeed",      "", false, false},
        {"network",  "Lobby",           "", false, false},
        {"network",  "LastAddress",     "", false, false},
        {"network",  "Colour",          "", false, false},
        {"network",  "ShowNames",       "", false, false},
        {"network",  "ShowCircles",     "", false, false},
        {"graphics", "ControlPanel",    "", false, false},
        {"input",    "PadMenus",        "", false, false},
        {"input",    "PadPointerSpeed", "", false, false},
    };
    const int count = (int)(sizeof(settings) / sizeof(settings[0]));
    snprintf(settings[0].value, 64, "%s", abyss_configuration.graphics.scale_quality);
    snprintf(settings[1].value, 64, "%s", abyss_configuration.graphics.fullscreen ? "true" : "false");
    if (abyss_configuration.graphics.window_width > 0) {
        snprintf(settings[2].value, 64, "%dx%d", abyss_configuration.graphics.window_width,
                 abyss_configuration.graphics.window_height);
    } else {
        snprintf(settings[2].value, 64, "1080p");
        settings[2].commented = true;
    }
    snprintf(settings[3].value, 64, "%.2f", abyss_configuration.audio.master_volume);
    snprintf(settings[4].value, 64, "%.2f", abyss_configuration.audio.music_volume);
    snprintf(settings[5].value, 64, "%.2f", abyss_configuration.audio.sfx_volume);
    snprintf(settings[6].value, 64, "%.2f", abyss_configuration.audio.ui_volume);
    snprintf(settings[7].value, 64, "%.2f", abyss_configuration.audio.speech_volume);
    if (abyss_configuration.graphics.frame_rate == 0) {
        snprintf(settings[8].value, 64, "unlimited");
    } else {
        snprintf(settings[8].value, 64, "%d", abyss_configuration.graphics.frame_rate);
    }
    snprintf(settings[9].value, 64, "%d", abyss_configuration.graphics.brightness);
    snprintf(settings[10].value, 64, "%d", abyss_configuration.graphics.contrast);
    snprintf(settings[11].value, 64, "%d", abyss_configuration.graphics.gamma);
    snprintf(settings[12].value, 64, "%d", abyss_configuration.input.mouse_speed_x);
    snprintf(settings[13].value, 64, "%d", abyss_configuration.input.mouse_speed_y);
    snprintf(settings[14].value, 64, "%s", abyss_configuration.input.match_axes ? "true" : "false");
    snprintf(settings[15].value, 64, "%d", abyss_configuration.input.wheel_speed);
    snprintf(settings[16].value, 64, "%.63s", abyss_configuration.network.lobby);
    snprintf(settings[17].value, 64, "%.63s", abyss_configuration.network.last_address);
    settings[16].commented = abyss_configuration.network.lobby[0] == '\0';
    settings[17].commented = abyss_configuration.network.last_address[0] == '\0';
    snprintf(settings[18].value, 64, "%d", abyss_configuration.network.color);
    snprintf(settings[19].value, 64, "%s", abyss_configuration.network.show_names ? "true" : "false");
    snprintf(settings[20].value, 64, "%s", abyss_configuration.network.show_circles ? "true" : "false");
    snprintf(settings[21].value, 64, "%s", abyss_configuration.graphics.modern_panel ? "Modern" : "Original");
    snprintf(settings[22].value, 64, "%s", abyss_configuration.input.pad_cursor ? "Cursor" : "Console");
    snprintf(settings[23].value, 64, "%d", abyss_configuration.input.pad_pointer);

    // Read it all, then write it back with those lines changed (and any missing ones added to their section)
    FILE  *in         = fopen(abyss_configuration.ini_path, "r");
    char **lines      = NULL;
    int    line_count = 0;
    if (in != NULL) {
        char buffer[MAX_LINE_LEN];
        while (fgets(buffer, sizeof(buffer), in) != NULL) {
            char **grown = realloc(lines, sizeof(char *) * (size_t)(line_count + 1));
            FAIL_IF_NULL(grown);
            lines                           = grown;
            buffer[strcspn(buffer, "\r\n")] = '\0';
            lines[line_count++]             = strdup(buffer);
        }
        fclose(in);
    }
    FILE *out = fopen(abyss_configuration.ini_path, "w");
    if (out == NULL) {
        LOG_WARN("Could not write %s", abyss_configuration.ini_path);
        for (int i = 0; i < line_count; i++) {
            free(lines[i]);
        }
        free(lines);
        return false;
    }

    char section[64] = "";
    for (int i = 0; i <= line_count; i++) {
        const char *line = i < line_count ? lines[i] : NULL;
        const char *text = line;
        while (text != NULL && isspace((unsigned char)*text)) {
            text++;
        }
        const bool new_section = text == NULL || text[0] == '[';
        if (new_section) {
            // Before leaving a section: the settings it should have and didn't
            for (int s = 0; s < count; s++) {
                if (!settings[s].written && strcmp(settings[s].section, section) == 0) {
                    fprintf(out, "%s%s = %s\n", settings[s].commented ? "# " : "", settings[s].key, settings[s].value);
                    settings[s].written = true;
                }
            }
            if (text == NULL) {
                break;
            }
            const char  *end    = strchr(text, ']');
            const size_t length = end != NULL ? (size_t)(end - text - 1) : strlen(text + 1);
            snprintf(section, sizeof(section), "%.*s", (int)length, text + 1);
            for (char *c = section; *c != '\0'; c++) {
                *c = (char)tolower((unsigned char)*c);
            }
            fprintf(out, "%s\n", line);
            continue;
        }
        // "Key = value" (or "# Key = value" for one we write commented)
        const bool  comment = text[0] == '#' || text[0] == ';';
        const char *body    = comment ? text + 1 : text;
        while (isspace((unsigned char)*body)) {
            body++;
        }
        char key[64] = "";
        sscanf(body, "%63[^= \t]", key);
        bool replaced = false;
        for (int s = 0; s < count && strchr(body, '=') != NULL; s++) {
            if (settings[s].written || strcmp(settings[s].section, section) != 0 ||
                !AbyssConfiguration__SameWord(key, settings[s].key)) {
                continue;
            }
            if (comment && !settings[s].commented) {
                break; // a commented example: leave it, the real line is added at the end of the section
            }
            fprintf(out, "%s%s = %s\n", settings[s].commented ? "# " : "", settings[s].key, settings[s].value);
            settings[s].written = true;
            replaced            = true;
            break;
        }
        if (!replaced) {
            fprintf(out, "%s\n", line);
        }
    }
    // Sections the file didn't have
    for (int s = 0; s < count; s++) {
        if (settings[s].written) {
            continue;
        }
        fprintf(out, "\n[%c%s]\n", toupper((unsigned char)settings[s].section[0]), settings[s].section + 1);
        for (int t = s; t < count; t++) {
            if (!settings[t].written && strcmp(settings[t].section, settings[s].section) == 0) {
                fprintf(out, "%s%s = %s\n", settings[t].commented ? "# " : "", settings[t].key, settings[t].value);
                settings[t].written = true;
            }
        }
    }
    fclose(out);
    for (int i = 0; i < line_count; i++) {
        free(lines[i]);
    }
    free(lines);
    return true;
}

const char *AbyssConfiguration_GetConfigFolder(void) {
    return abyss_configuration.config_folder != NULL ? abyss_configuration.config_folder : ".";
}
