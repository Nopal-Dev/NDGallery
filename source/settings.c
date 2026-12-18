// NXGallery - settings and translations
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

Settings g_set;

const int k_initial_options[] = {10, 20, 30, 50, 100};
const int k_initial_option_count = 5;

// blue, red, green, purple, orange, pink, teal, yellow
const u32 k_accents[ACCENT_COUNT] = {
    0x3D8BFF, 0xFF4D5E, 0x2FBF71, 0x9B6BFF, 0xFF8A3D, 0xFF5FA8, 0x1FB5B0, 0xF2C230,
};

void settings_defaults(Settings *s) {
    s->lang = 0;
    s->theme = 0;
    s->accent = 0;
    s->initial_items = 10;
    s->columns = 4;
    s->sort_oldest = 0;
    s->group_by_day = 1;
    s->share_pin = 1;
    s->name_style = 0;
    s->auto_update = 1;
}

static void path(char *out, size_t len) { snprintf(out, len, "%s/settings.ini", plat_config_dir()); }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void settings_load(void) {
    settings_defaults(&g_set);
    g_set.lang = plat_system_lang();
    char p[256];
    path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char key[64];
        int v;
        if (sscanf(line, "%63[^=]=%d", key, &v) != 2) continue;
        if (!strcmp(key, "lang")) g_set.lang = clampi(v, 0, 1);
        else if (!strcmp(key, "theme")) g_set.theme = clampi(v, 0, 1);
        else if (!strcmp(key, "accent")) g_set.accent = clampi(v, 0, ACCENT_COUNT - 1);
        else if (!strcmp(key, "initial_items")) g_set.initial_items = clampi(v, 1, 500);
        else if (!strcmp(key, "columns")) g_set.columns = clampi(v, 3, 6);
        else if (!strcmp(key, "sort_oldest")) g_set.sort_oldest = clampi(v, 0, 1);
        else if (!strcmp(key, "group_by_day")) g_set.group_by_day = clampi(v, 0, 1);
        else if (!strcmp(key, "share_pin")) g_set.share_pin = clampi(v, 0, 1);
        else if (!strcmp(key, "name_style")) g_set.name_style = clampi(v, 0, 1);
        else if (!strcmp(key, "auto_update")) g_set.auto_update = clampi(v, 0, 1);
    }
    fclose(f);
}

void settings_save(void) {
    mkdir(plat_config_dir(), 0777);
    char p[256];
    path(p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "lang=%d\ntheme=%d\naccent=%d\ninitial_items=%d\ncolumns=%d\nsort_oldest=%d\ngroup_by_day=%d\nshare_pin=%d\nname_style=%d\nauto_update=%d\n",
            g_set.lang, g_set.theme, g_set.accent, g_set.initial_items, g_set.columns, g_set.sort_oldest,
            g_set.group_by_day, g_set.share_pin, g_set.name_style, g_set.auto_update);
    fclose(f);
}

Theme theme_current(void) {
    Theme t;
    if (g_set.theme == 0) {
        t.bg = 0x121316; t.surface = 0x1C1E23; t.surface2 = 0x272A31;
        t.text = 0xF1F2F4; t.text2 = 0x9EA4AF; t.line = 0x30333B;
    } else {
        t.bg = 0xF3F4F6; t.surface = 0xFFFFFF; t.surface2 = 0xE4E6EA;
        t.text = 0x16181C; t.text2 = 0x5B616C; t.line = 0xD5D8DE;
    }
    t.accent = k_accents[g_set.accent];
    t.on_accent = (g_set.accent == 7) ? 0x16181C : 0xFFFFFF; // dark text on yellow
    return t;
}

static const char *k_str[S_COUNT][2] = {
    [S_TAB_ALL] = {"All", "Todo"},
    [S_TAB_SHOTS] = {"Screenshots", "Capturas"},
    [S_TAB_VIDEOS] = {"Videos", "Videos"},
    [S_TAB_GAMES] = {"Games", "Juegos"},
    [S_ITEMS] = {"items", "elementos"},
    [S_LOADING] = {"Loading album...", "Cargando el álbum..."},
    [S_EMPTY] = {"Nothing here yet", "Aún no hay nada aquí"},
    [S_EMPTY_HINT] = {"Hold the Capture button in a game to save screenshots and clips.",
                      "Mantén presionado el botón de captura en un juego para guardar capturas y clips."},
    [S_ALBUM_ERROR] = {"Couldn't read the album.", "No se pudo leer el álbum."},
    [S_SHOWING] = {"Showing %d of %d", "Mostrando %d de %d"},
    [S_LOAD_MORE_HINT] = {"Keep scrolling to load %d more", "Sigue bajando para cargar %d más"},
    [S_H_OPEN] = {"Open", "Abrir"},
    [S_H_BACK] = {"Back", "Atrás"},
    [S_H_SELECT] = {"Select", "Seleccionar"},
    [S_H_SHARE] = {"Share", "Compartir"},
    [S_H_SETTINGS] = {"Settings", "Ajustes"},
    [S_H_EXIT] = {"Exit", "Salir"},
    [S_H_TAB] = {"Tab", "Pestaña"},
    [S_H_ZOOM] = {"Zoom", "Zoom"},
    [S_H_PREVNEXT] = {"Prev / Next", "Anterior / Siguiente"},
    [S_H_CHANGE] = {"Change", "Cambiar"},
    [S_H_TOGGLE] = {"Mark", "Marcar"},
    [S_H_DONE] = {"Done", "Listo"},
    [S_SELECTED] = {"%d selected", "%d seleccionados"},
    [S_VIDEO] = {"VIDEO", "VIDEO"},
    [S_VIDEO_NOTE] = {"", ""},
    [S_SCREENSHOT] = {"Screenshot", "Captura"},
    [S_SHARE_TITLE] = {"Send to your phone or PC", "Mandar a tu celular o PC"},
    [S_SHARE_STEP1] = {"Connect your phone or PC to the same Wi-Fi as the Switch.",
                       "Conecta tu celular o PC al mismo Wi-Fi que la Switch."},
    [S_SHARE_STEP2] = {"Scan the QR code or open this address:", "Escanea el QR o abre esta dirección:"},
    [S_SHARE_STEP3] = {"Tap a photo to see it, or select several and download them.",
                       "Toca una foto para verla, o selecciona varias y descárgalas."},
    [S_SHARE_PIN] = {"PIN", "PIN"},
    [S_SHARE_NO_PIN] = {"PIN is off: anyone on this Wi-Fi can open the gallery.",
                        "PIN desactivado: cualquiera en este Wi-Fi puede abrir la galería."},
    [S_SHARE_RUNNING] = {"Sharing is on while this screen is open", "Se comparte mientras esta pantalla esté abierta"},
    [S_SHARE_REQUESTS] = {"%d files sent", "%d archivos enviados"},
    [S_SHARE_NO_NET] = {"The Switch isn't connected to Wi-Fi.", "La Switch no está conectada a Wi-Fi."},
    [S_SHARE_ERROR] = {"Couldn't start sharing (port busy).", "No se pudo empezar a compartir (puerto ocupado)."},
    [S_SHARE_SELECTED_NOTE] = {"Your %d selected items appear first on the page.",
                               "Tus %d elementos seleccionados aparecen primero en la página."},
    [S_SETTINGS] = {"Settings", "Ajustes"},
    [S_SET_LANG] = {"Language", "Idioma"},
    [S_SET_THEME] = {"Theme", "Tema"},
    [S_SET_ACCENT] = {"Accent color", "Color principal"},
    [S_SET_INITIAL] = {"Items loaded at start", "Elementos al iniciar"},
    [S_SET_COLUMNS] = {"Grid columns", "Columnas de la cuadrícula"},
    [S_SET_SORT] = {"Sort order", "Orden"},
    [S_SET_GROUP] = {"Group by day", "Agrupar por día"},
    [S_SET_PIN] = {"PIN when sharing", "PIN al compartir"},
    [S_SET_NAMES] = {"Downloaded file names", "Nombre de los archivos descargados"},
    [S_SET_RESET] = {"Reset to defaults", "Restablecer valores"},
    [S_SET_ABOUT] = {"NXGallery " APP_VERSION " · free software (MIT)", "NXGallery " APP_VERSION " · software libre (MIT)"},
    [S_DARK] = {"Dark", "Oscuro"},
    [S_LIGHT] = {"Light", "Claro"},
    [S_NEWEST] = {"Newest first", "Más recientes primero"},
    [S_OLDEST] = {"Oldest first", "Más antiguos primero"},
    [S_ON] = {"On", "Sí"},
    [S_OFF] = {"Off", "No"},
    [S_NAME_GAME] = {"Game_2026-12-18_14-30-05", "Juego_2026-12-18_14-30-05"},
    [S_NAME_DATE] = {"2026-12-18_14-30-05", "2026-12-18_14-30-05"},
    [S_RESET_DONE] = {"Settings restored", "Ajustes restablecidos"},
    [S_SET_LANG_DESC] = {"Language of the app and of the web page.", "Idioma de la app y de la página web."},
    [S_SET_THEME_DESC] = {"Dark or light background.", "Fondo oscuro o claro."},
    [S_SET_ACCENT_DESC] = {"Color for highlights, tabs and buttons.", "Color de resaltado, pestañas y botones."},
    [S_SET_INITIAL_DESC] = {"How many items load when the app opens, and how many more load each time you reach the end.",
                            "Cuántos elementos cargan al abrir la app, y cuántos más cada vez que llegas al final."},
    [S_SET_COLUMNS_DESC] = {"How many thumbnails per row.", "Cuántas miniaturas por fila."},
    [S_SET_SORT_DESC] = {"Order of the gallery.", "Orden de la galería."},
    [S_SET_GROUP_DESC] = {"Show a date header for each day.", "Mostrar un encabezado con la fecha de cada día."},
    [S_SET_PIN_DESC] = {"Ask for a PIN on the web page. The QR code already includes it.",
                        "Pedir un PIN en la página web. El código QR ya lo incluye."},
    [S_SET_NAMES_DESC] = {"Name used when files are downloaded.", "Nombre que usan los archivos al descargarse."},
    [S_SET_RESET_DESC] = {"Press A to restore every setting.", "Presiona A para restablecer todos los ajustes."},
    [S_GAME_FILES] = {"%d files", "%d archivos"},
    [S_UNKNOWN_GAME] = {"Unknown game", "Juego desconocido"},
    [S_SYSTEM] = {"System", "Sistema"},
    [S_H_PLAY] = {"Play", "Jugar"},
    [S_PLAY_TITLE] = {"Open this game?", "¿Abrir este juego?"},
    [S_PLAY_BODY] = {"NXGallery will close and the game will start.", "NXGallery se va a cerrar y empezará el juego."},
    [S_PLAY_GO] = {"Play", "Jugar"},
    [S_PLAY_CANCEL] = {"Cancel", "Cancelar"},
    [S_PLAY_APPLET] = {"To open games from here, start NXGallery by holding R while launching a game.", "Para abrir juegos desde aquí, abre NXGallery manteniendo R al iniciar un juego."},
    [S_PLAY_FAILED] = {"The game could not be started.", "No se pudo abrir el juego."},
    [S_PLAY_NOT_INSTALLED] = {"This game is not installed.", "Este juego no está instalado."},
    [S_SET_UPDATES] = {"Check for updates", "Buscar actualizaciones"},
    [S_SET_UPDATES_DESC] = {"Look for a new version on GitHub each time the app opens.",
                            "Buscar una versión nueva en GitHub cada vez que se abre la app."},
    [S_SET_CHECK] = {"Check now", "Buscar ahora"},
    [S_SET_CHECK_DESC] = {"Press A to look for a new version now. Needs an internet connection.",
                          "Presiona A para buscar una versión nueva ahora. Necesita conexión a internet."},
    [S_UPD_CHECKING] = {"Checking...", "Buscando..."},
    [S_UPD_LATEST] = {"You have the latest version", "Tienes la versión más reciente"},
    [S_UPD_AVAILABLE] = {"Version %s available", "Versión %s disponible"},
    [S_UPD_ERROR] = {"Couldn't check (%s)", "No se pudo revisar (%s)"},
    [S_UPD_TITLE] = {"Update available", "Actualización disponible"},
    [S_UPD_BODY] = {"NXGallery %s is ready to install. You have %s.", "NXGallery %s está lista para instalarse. Tienes la %s."},
    [S_UPD_NOW] = {"Update", "Actualizar"},
    [S_UPD_LATER] = {"Later", "Después"},
    [S_UPD_DOWNLOADING] = {"Downloading update...", "Descargando la actualización..."},
    [S_UPD_DONE] = {"Update installed", "Actualización instalada"},
    [S_UPD_RESTART] = {"Press A to restart NXGallery.", "Presiona A para reiniciar NXGallery."},
    [S_UPD_FAILED] = {"The update failed (%s). Nothing was changed.", "La actualización falló (%s). No se cambió nada."},
    [S_H_PLAYPAUSE] = {"Play / Pause", "Reproducir / Pausa"},
    [S_H_SEEK] = {"-5s / +5s", "-5 s / +5 s"},
    [S_PLAYER_ERROR] = {"This clip can't be played.", "Este clip no se puede reproducir."},
    [S_PLAYER_LOADING] = {"Loading clip...", "Cargando clip..."},
    [S_UPD_OFFLINE] = {"no internet connection", "sin conexión a internet"},
    [S_H_STATS] = {"Performance", "Rendimiento"},
    [S_APPLET_TIP] = {"For smoother clips, open NXGallery by holding R while starting a game.",
                      "Para clips más fluidos, abre NXGallery manteniendo R al iniciar un juego."},
    [S_ST_DECODE] = {"Decoded", "Decodificados"},
    [S_ST_SHOWN] = {"Shown", "Mostrados"},
    [S_ST_DROPPED] = {"Skipped frames", "Cuadros saltados"},
    [S_ST_LEVEL] = {"Saving level", "Nivel de ahorro"},
    [S_ST_THREADS] = {"Decoder threads", "Hilos del decodificador"},
    [S_ST_MODE] = {"Mode", "Modo"},
    [S_ST_MEM] = {"Clip in memory", "Clip en memoria"},
    [S_ST_APP] = {"application", "aplicación"},
    [S_ST_APPLET] = {"applet (Album)", "applet (Álbum)"},
};

const char *T(StrId id) {
    const char *s = k_str[id][g_set.lang ? 1 : 0];
    return s ? s : "";
}

static const char *k_months[2][12] = {
    {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"},
    {"enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre"},
};
static const char *k_days[2][7] = {
    {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"},
    {"domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado"},
};

const char *month_name(int m) { return k_months[g_set.lang ? 1 : 0][(m - 1) % 12]; }
const char *weekday_name(int w) { return k_days[g_set.lang ? 1 : 0][w % 7]; }

static int weekday(int y, int m, int d) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

void format_day(char *out, size_t len, int y, int m, int d) {
    if (m < 1 || m > 12) { snprintf(out, len, "%04d", y); return; }
    const char *wd = weekday_name(weekday(y, m, d));
    if (g_set.lang) {
        snprintf(out, len, "%c%s, %d de %s de %d", wd[0] - 32, wd + 1, d, month_name(m), y);
    } else {
        snprintf(out, len, "%s, %s %d, %d", wd, month_name(m), d, y);
    }
}
