#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#define SEP "\\"
#else
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#define MKDIR(p) mkdir((p), 0755)
#define SEP "/"
#endif

static settings_t current = { .return_mode = RETURN_PEEK, .look = LOOK_PLAIN, .screen_off_s = 15 * 60,
                              .music_mixer = "DAC", .music_volume = 60, .enter_bell = true };
static char file_path[544];     /* dir_path ＋ "/ui.conf" が必ず入る長さ */
static char dir_path[512];

static const char *const return_names[] = { "never", "peek", "always" };
static const char *const swipe_pad_names[] = { "off", "stay", "return" };
static const char *const media_source_names[] = { "pc", "skjar" };
static const char *const key_sound_names[] = { "off", "clack", "thock", "snap" };
static const char *const look_names[] = { "plain", "glass", "steam", "sport", "cyber", "term" };
/* widgets=pomodoro,news のように、有効なものをカンマで並べる */
static const char *const widget_names[SETTINGS_WIDGETS] = { "none", "typing", "pomodoro", "weather", "news", "muse" };

/* ホームのフォルダ（わからなければ NULL） */
static const char *home_dir(void)
{
#if defined(_WIN32)
    return getenv("USERPROFILE");
#else
    const char *home = getenv("HOME");
    /* systemd のサービスには HOME が無い。fetch_*.py（Python の expanduser）と同じく、ユーザーの
     * 情報からホームを引く（root なら /root）。そうしないと UI だけ /.config/skjar を見てしまう */
    if (!home || !*home) {
        const struct passwd *pw = getpwuid(getuid());
        home = pw ? pw->pw_dir : NULL;
    }
    return home;
#endif
}

static void default_path(void)
{
#if defined(_WIN32)
    const char *base = getenv("APPDATA");
    snprintf(dir_path, sizeof dir_path, "%s" SEP "skjar", base ? base : ".");
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = home_dir();
    if (xdg && *xdg)
        snprintf(dir_path, sizeof dir_path, "%s/skjar", xdg);
    else
        snprintf(dir_path, sizeof dir_path, "%s/.config/skjar", home ? home : ".");
#endif
    snprintf(file_path, sizeof file_path, "%s" SEP "ui.conf", dir_path);
}

void settings_load(const char *path)
{
    if (path) {
        snprintf(file_path, sizeof file_path, "%s", path);
        dir_path[0] = '\0';
    } else {
        default_path();
    }

    FILE *f = fopen(file_path, "r");
    if (!f)
        return;     /* まだ保存していない。初期値のまま */
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *key = line, *val = eq + 1;
        if (strcmp(key, "return_mode") == 0) {
            for (int i = 0; i < 3; i++)
                if (strcmp(val, return_names[i]) == 0)
                    current.return_mode = (return_mode_t)i;
            if (strcmp(val, "key") == 0)        /* Peek の前の名前（By key） */
                current.return_mode = RETURN_PEEK;
        } else if (strcmp(key, "look") == 0) {
            for (int i = 0; i < LOOK_COUNT; i++)
                if (strcmp(val, look_names[i]) == 0)
                    current.look = (look_t)i;
            if (strcmp(val, "picture") == 0)    /* Glass の前の名前。保存し直すと glass になる */
                current.look = LOOK_GLASS;
        } else if (strcmp(key, "widget") == 0) {
            for (int i = 0; i < SETTINGS_WIDGETS; i++)
                if (strcmp(val, widget_names[i]) == 0)
                    current.shown_widget = i;
        } else if (strcmp(key, "widgets") == 0) {
            char list[128];
            snprintf(list, sizeof list, "%s", val);
            for (char *name = strtok(list, ","); name; name = strtok(NULL, ","))
                for (int i = 1; i < SETTINGS_WIDGETS; i++)
                    if (strcmp(name, widget_names[i]) == 0)
                        current.widgets[i] = true;
        } else if (strcmp(key, "news_feeds") == 0) {
            snprintf(current.news_feeds, sizeof current.news_feeds, "%s", val);
        } else if (strcmp(key, "weather_city") == 0) {
            snprintf(current.weather_city, sizeof current.weather_city, "%s", val);
        } else if (strcmp(key, "swipe_pad") == 0) {
            for (int i = 0; i < 3; i++)
                if (strcmp(val, swipe_pad_names[i]) == 0)
                    current.swipe_pad = (swipe_pad_t)i;
        } else if (strcmp(key, "screen_off") == 0) {
            /* 秒。0 は消さない。System タブで選べる値のほかも書ける（試すときの 10 など） */
            char *end;
            long v = strtol(val, &end, 10);
            if (end != val && *end == '\0' && v >= 0 && v <= SETTINGS_SCREEN_OFF_MAX_S)
                current.screen_off_s = (int)v;
        } else if (strcmp(key, "media_source") == 0) {
            for (int i = 0; i < 2; i++)
                if (strcmp(val, media_source_names[i]) == 0)
                    current.media_source = (media_source_t)i;
        } else if (strcmp(key, "music_dir") == 0) {
            snprintf(current.music_dir, sizeof current.music_dir, "%s", val);
        } else if (strcmp(key, "music_mixer") == 0) {
            snprintf(current.music_mixer, sizeof current.music_mixer, "%s", val);
        } else if (strcmp(key, "key_sound") == 0) {
            current.key_sound = 0;
            for (int i = 0; i < 4; i++)
                if (strcmp(val, key_sound_names[i]) == 0)
                    current.key_sound = i;
        } else if (strcmp(key, "enter_bell") == 0) {
            current.enter_bell = strcmp(val, "off") != 0;
        } else if (strcmp(key, "music_volume") == 0) {
            char *end;
            long v = strtol(val, &end, 10);
            if (end != val && *end == '\0' && v >= 0 && v <= 100)
                current.music_volume = (int)v;
        }
    }
    fclose(f);
    fprintf(stderr, "settings: loaded %s\n", file_path);
}

static bool readonly;

void settings_set_readonly(bool ro)
{
    readonly = ro;
}

bool settings_is_readonly(void)
{
    return readonly;
}

void settings_save(void)
{
    if (readonly)
        return;
    if (dir_path[0]) {
        /* 1 段上（~/.config）がないときもあるので、2 段まで作る */
        char parent[512];
        snprintf(parent, sizeof parent, "%s", dir_path);
        char *last = strrchr(parent, SEP[0]);
        if (last) {
            *last = '\0';
            MKDIR(parent);
        }
        MKDIR(dir_path);
    }
    FILE *f = fopen(file_path, "w");
    if (!f) {
        fprintf(stderr, "settings: cannot write %s\n", file_path);
        return;
    }
    fprintf(f, "return_mode=%s\n", return_names[current.return_mode]);
    fprintf(f, "look=%s\n", look_names[current.look]);
    fprintf(f, "widgets=");
    bool first = true;
    for (int i = 1; i < SETTINGS_WIDGETS; i++) {
        if (current.widgets[i]) {
            fprintf(f, "%s%s", first ? "" : ",", widget_names[i]);
            first = false;
        }
    }
    fprintf(f, "\n");
    fprintf(f, "widget=%s\n", widget_names[current.shown_widget]);
    if (current.news_feeds[0])
        fprintf(f, "news_feeds=%s\n", current.news_feeds);
    if (current.weather_city[0])
        fprintf(f, "weather_city=%s\n", current.weather_city);
    fprintf(f, "swipe_pad=%s\n", swipe_pad_names[current.swipe_pad]);
    fprintf(f, "screen_off=%d\n", current.screen_off_s);
    fprintf(f, "media_source=%s\n", media_source_names[current.media_source]);
    if (current.music_dir[0])
        fprintf(f, "music_dir=%s\n", current.music_dir);
    fprintf(f, "music_mixer=%s\n", current.music_mixer);
    fprintf(f, "music_volume=%d\n", current.music_volume);
    fprintf(f, "key_sound=%s\n", key_sound_names[current.key_sound]);
    fprintf(f, "enter_bell=%s\n", current.enter_bell ? "on" : "off");
    fclose(f);
}

settings_t *settings(void)
{
    return &current;
}

const char *settings_music_dir(void)
{
    static char path[512];
    if (current.music_dir[0])
        return current.music_dir;
    const char *home = home_dir();
    snprintf(path, sizeof path, "%s" SEP "Music", home ? home : ".");
    return path;
}

const char *settings_cache_dir(void)
{
    static char path[512];
#if defined(_WIN32)
    const char *base = getenv("LOCALAPPDATA");
    snprintf(path, sizeof path, "%s" SEP "skjar", base ? base : ".");
#else
    const char *xdg = getenv("XDG_CACHE_HOME");
    const char *home = home_dir();
    if (xdg && *xdg)
        snprintf(path, sizeof path, "%s/skjar", xdg);
    else
        snprintf(path, sizeof path, "%s/.cache/skjar", home ? home : ".");
#endif
    return path;
}

const char *settings_dir(void)
{
    if (!dir_path[0]) {
        /* --config で渡したファイルのあるフォルダ */
        snprintf(dir_path, sizeof dir_path, "%.511s", file_path);
        char *sep = strrchr(dir_path, SEP[0]);
#if defined(_WIN32)
        char *slash = strrchr(dir_path, '/');
        if (slash && (!sep || slash > sep))
            sep = slash;
#endif
        if (sep)
            *sep = '\0';
        else
            snprintf(dir_path, sizeof dir_path, ".");
    }
    return dir_path;
}
