#include <gtk/gtk.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

struct FormatOption {
    std::string label;
    std::string value;
};

struct ProxyConfig {
    bool enabled = false;
    std::string url = "socks5h://172.16.120.20:42946";
    std::string username;
    std::string password;

    std::string effective_url() const {
        if (!enabled || url.empty()) return "";
        if (username.empty()) return url;
        size_t scheme_pos = url.find("://");
        if (scheme_pos == std::string::npos) return url;
        std::string scheme = url.substr(0, scheme_pos + 3);
        std::string rest = url.substr(scheme_pos + 3);
        std::string auth = username;
        if (!password.empty()) auth += ":" + password;
        return scheme + auth + "@" + rest;
    }
};

struct AppState {
    std::string exe_path;
    std::string app_dir;
    std::string lib_dir;
    std::string medias_dir;
    std::string config_file;

    ProxyConfig proxy;
    bool is_busy = false;
    std::vector<FormatOption> formats;

    GtkWidget *window = nullptr;
    GtkWidget *url_entry = nullptr;
    GtkWidget *format_dropdown = nullptr;
    GtkWidget *check_url_btn = nullptr;
    GtkWidget *install_tools_btn = nullptr;
    GtkWidget *check_tools_btn = nullptr;
    GtkWidget *shortcut_btn = nullptr;
    GtkWidget *proxy_btn = nullptr;
    GtkWidget *about_btn = nullptr;
    GtkWidget *download_btn = nullptr;
    GtkWidget *progress_bar = nullptr;
    GtkTextView *log_view = nullptr;
};

static std::string get_executable_path() {
    char buf[4096] = {0};
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        return std::string(buf, static_cast<size_t>(len));
    }
    return "./medias_downloader_gtk";
}

static std::string get_dirname(const std::string &path) {
    size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) return path.substr(0, slash);
    return ".";
}

static void append_log(AppState *st, const std::string &text) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(st->log_view);
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    std::string line = text;
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    line += "\n";
    gtk_text_buffer_insert(buf, &end, line.c_str(), -1);
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_view_scroll_to_iter(st->log_view, &end, 0.0, FALSE, 0.0, 1.0);
}

static std::string install_embedded_icon_to_user_theme() {
    const char *data_dir = g_get_user_data_dir();
    std::string icon_dir = std::string(data_dir) + "/icons/hicolor/256x256/apps";
    g_mkdir_with_parents(icon_dir.c_str(), 0755);
    std::string icon_path = icon_dir + "/medias_downloader_gtk.png";

    GBytes *bytes = g_resources_lookup_data("/fr/local/medias_downloader_gtk/icon.png",
                                            G_RESOURCE_LOOKUP_FLAGS_NONE, nullptr);
    if (bytes) {
        gsize len = 0;
        const void *data = g_bytes_get_data(bytes, &len);
        g_file_set_contents(icon_path.c_str(), static_cast<const char *>(data), static_cast<gssize>(len), nullptr);
        g_bytes_unref(bytes);
    }
    return icon_path;
}

static void create_desktop_entry(AppState *st) {
    std::string icon_path = install_embedded_icon_to_user_theme();
    const char *data_dir = g_get_user_data_dir();
    std::string apps_dir = std::string(data_dir) + "/applications";
    g_mkdir_with_parents(apps_dir.c_str(), 0755);

    std::string desktop_path = apps_dir + "/medias_downloader_gtk.desktop";
    std::string content =
        "[Desktop Entry]\n"
        "Version=1.0\n"
        "Type=Application\n"
        "Name=Medias Downloader (GTK4)\n"
        "Comment=Télécharge les vidéos (AV1 + Opus) et audios (Opus) via yt-dlp et ffmpeg\n"
        "Exec=\"" + st->exe_path + "\"\n"
        "Icon=" + icon_path + "\n"
        "Terminal=false\n"
        "Categories=AudioVideo;Network;\n"
        "StartupWMClass=fr.local.medias_downloader_gtk\n";

    GError *err = nullptr;
    if (g_file_set_contents(desktop_path.c_str(), content.c_str(), static_cast<gssize>(content.size()), &err)) {
        chmod(desktop_path.c_str(), 0755);
        append_log(st, "[OK] Icône installée : " + icon_path);
        append_log(st, "[OK] Raccourci créé : " + desktop_path);
    } else {
        append_log(st, std::string("[ERREUR] Impossible de créer le .desktop : ") + (err ? err->message : ""));
        if (err) g_error_free(err);
    }
}

static void update_proxy_button(AppState *st) {
    if (!st->proxy_btn) return;
    if (st->proxy.enabled) {
        gtk_button_set_label(GTK_BUTTON(st->proxy_btn), "Proxy (ON)");
        gtk_widget_add_css_class(st->proxy_btn, "suggested-action");
    } else {
        gtk_button_set_label(GTK_BUTTON(st->proxy_btn), "Proxy");
        gtk_widget_remove_css_class(st->proxy_btn, "suggested-action");
    }
}

static void load_proxy_config(AppState *st) {
    GKeyFile *kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, st->config_file.c_str(), G_KEY_FILE_NONE, nullptr)) {
        st->proxy.enabled = g_key_file_get_boolean(kf, "proxy", "enabled", nullptr);
        gchar *u = g_key_file_get_string(kf, "proxy", "url", nullptr);
        gchar *usr = g_key_file_get_string(kf, "proxy", "username", nullptr);
        gchar *pwd = g_key_file_get_string(kf, "proxy", "password", nullptr);
        if (u && strlen(u) > 0) st->proxy.url = u;
        if (usr) st->proxy.username = usr;
        if (pwd) st->proxy.password = pwd;
        g_free(u);
        g_free(usr);
        g_free(pwd);
    }
    if (st->proxy.url.empty()) {
        st->proxy.url = "socks5h://172.16.120.20:42946";
    }
    g_key_file_free(kf);
}

static void save_proxy_config(AppState *st) {
    gchar *dir = g_path_get_dirname(st->config_file.c_str());
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);

    GKeyFile *kf = g_key_file_new();
    g_key_file_set_boolean(kf, "proxy", "enabled", st->proxy.enabled);
    g_key_file_set_string(kf, "proxy", "url", st->proxy.url.c_str());
    g_key_file_set_string(kf, "proxy", "username", st->proxy.username.c_str());
    g_key_file_set_string(kf, "proxy", "password", st->proxy.password.c_str());
    g_key_file_save_to_file(kf, st->config_file.c_str(), nullptr);
    g_key_file_free(kf);
}

static void set_busy(AppState *st, bool busy, const char *label = "Prêt") {
    st->is_busy = busy;
    gtk_widget_set_sensitive(st->check_url_btn, !busy);
    gtk_widget_set_sensitive(st->install_tools_btn, !busy);
    gtk_widget_set_sensitive(st->check_tools_btn, !busy);
    gtk_widget_set_sensitive(st->shortcut_btn, !busy);
    gtk_widget_set_sensitive(st->proxy_btn, !busy);
    gtk_widget_set_sensitive(st->download_btn, !busy);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(st->progress_bar), label);
    if (!busy) {
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(st->progress_bar), 0.0);
    }
}

static void rebuild_format_dropdown(AppState *st) {
    std::vector<const char *> items;
    items.reserve(st->formats.size() + 1);
    for (const auto &f : st->formats) items.push_back(f.label.c_str());
    items.push_back(nullptr);
    GtkStringList *model = gtk_string_list_new(items.data());
    gtk_drop_down_set_model(GTK_DROP_DOWN(st->format_dropdown), G_LIST_MODEL(model));
    g_object_unref(model);
}

static void reset_default_formats(AppState *st) {
    st->formats = {
        {
            "Vidéo (Auto : AV1 + Opus ou meilleure disponible)",
            "video:bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b"
        },
        {
            "Audio seul (Opus)",
            "audio:ba[acodec=opus]/ba/b"
        }
    };
    rebuild_format_dropdown(st);
}

static void append_ytdlp_base_args(AppState *st, std::vector<std::string> &args) {
    std::string eff = st->proxy.effective_url();
    if (!eff.empty()) {
        args.push_back("--proxy");
        args.push_back(eff);
    }
    std::string deno_bin = st->lib_dir + "/deno";
    if (g_file_test(deno_bin.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
        args.push_back("--js-runtimes");
        args.push_back("deno:" + deno_bin);
    }
}

static SoupSession *create_soup_session(AppState *st) {
    SoupSession *session = soup_session_new();
    soup_session_set_user_agent(session, "medias-downloader-gtk/1.2");
    std::string eff = st->proxy.effective_url();
    if (!eff.empty()) {
        if (eff.rfind("socks5h://", 0) == 0) {
            eff.replace(0, 10, "socks5://");
        } else if (eff.rfind("socks4a://", 0) == 0) {
            eff.replace(0, 10, "socks4://");
        }
        GProxyResolver *resolver = g_simple_proxy_resolver_new(eff.c_str(), nullptr);
        soup_session_set_proxy_resolver(session, resolver);
        g_object_unref(resolver);
    }
    return session;
}

static void check_tools(AppState *st) {
    g_mkdir_with_parents(st->lib_dir.c_str(), 0755);
    append_log(st, "Dossier de téléchargement : " + st->medias_dir);
    append_log(st, std::string("Proxy : ") + (st->proxy.enabled ? st->proxy.url : "Désactivé"));
    append_log(st, "--- Vérification du sous-dossier lib ---");

    struct Tool { const char *name; const char *flag; bool required; };
    const Tool tools[] = {
        {"ffmpeg", "-version", true},
        {"deno", "--version", true},
        {"yt-dlp", "--version", true}
    };
    bool all_ok = true;

    for (const auto &t : tools) {
        std::string bin = st->lib_dir + "/" + t.name;
        if (g_file_test(bin.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
            gchar *out = nullptr;
            gint status = 0;
            const gchar *argv[] = {bin.c_str(), t.flag, nullptr};
            if (g_spawn_sync(nullptr, const_cast<gchar **>(argv), nullptr, G_SPAWN_STDERR_TO_DEV_NULL,
                             nullptr, nullptr, &out, nullptr, &status, nullptr) && out) {
                std::string s(out);
                size_t nl = s.find('\n');
                if (nl != std::string::npos) s = s.substr(0, nl);
                append_log(st, std::string("[OK] ") + t.name + " -> " + (s.empty() ? "OK" : s));
            } else {
                append_log(st, std::string("[OK] ") + t.name + " présent");
            }
            g_free(out);
        } else {
            append_log(st, std::string("[MANQUANT] ") + t.name + " introuvable dans " + st->lib_dir);
            if (t.required) all_ok = false;
        }
    }

    append_log(st, all_ok
        ? "Statut : Prêt pour le téléchargement."
        : "Statut : Cliquez sur Install tools.");
}

// --- Fenêtre modale Proxy ---
struct ProxyDialogData {
    AppState *st;
    GtkWidget *dialog;
    GtkWidget *enable_check;
    GtkWidget *url_entry;
    GtkWidget *user_entry;
    GtkWidget *pass_entry;
};

static void on_proxy_save_clicked(GtkButton *, gpointer user_data) {
    auto *d = static_cast<ProxyDialogData *>(user_data);
    d->st->proxy.enabled = gtk_check_button_get_active(GTK_CHECK_BUTTON(d->enable_check));
    const char *u = gtk_editable_get_text(GTK_EDITABLE(d->url_entry));
    const char *usr = gtk_editable_get_text(GTK_EDITABLE(d->user_entry));
    const char *pwd = gtk_editable_get_text(GTK_EDITABLE(d->pass_entry));

    d->st->proxy.url = (u && strlen(u) > 0) ? u : "socks5h://172.16.120.20:42946";
    d->st->proxy.username = usr ? usr : "";
    d->st->proxy.password = pwd ? pwd : "";

    save_proxy_config(d->st);
    update_proxy_button(d->st);
    append_log(d->st, d->st->proxy.enabled
        ? "[PROXY] Activé : " + d->st->proxy.url
        : "[PROXY] Désactivé.");

    gtk_window_destroy(GTK_WINDOW(d->dialog));
    delete d;
}

static void on_proxy_cancel_clicked(GtkButton *, gpointer user_data) {
    auto *d = static_cast<ProxyDialogData *>(user_data);
    gtk_window_destroy(GTK_WINDOW(d->dialog));
    delete d;
}

static void open_proxy_dialog(AppState *st) {
    auto *d = new ProxyDialogData();
    d->st = st;
    d->dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(d->dialog), "Paramètres Proxy");
    gtk_window_set_transient_for(GTK_WINDOW(d->dialog), GTK_WINDOW(st->window));
    gtk_window_set_modal(GTK_WINDOW(d->dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(d->dialog), 460, 230);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    gtk_window_set_child(GTK_WINDOW(d->dialog), box);

    d->enable_check = gtk_check_button_new_with_label("Activer le proxy pour yt-dlp et les téléchargements");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(d->enable_check), st->proxy.enabled);
    gtk_box_append(GTK_BOX(box), d->enable_check);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);

    d->url_entry = gtk_entry_new();
    gtk_widget_set_hexpand(d->url_entry, TRUE);
    gtk_editable_set_text(GTK_EDITABLE(d->url_entry), st->proxy.url.c_str());

    d->user_entry = gtk_entry_new();
    gtk_widget_set_hexpand(d->user_entry, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->user_entry), "(optionnel)");
    gtk_editable_set_text(GTK_EDITABLE(d->user_entry), st->proxy.username.c_str());

    d->pass_entry = gtk_password_entry_new();
    gtk_widget_set_hexpand(d->pass_entry, TRUE);
    gtk_editable_set_text(GTK_EDITABLE(d->pass_entry), st->proxy.password.c_str());

    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("URL du proxy :"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), d->url_entry, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Identifiant :"), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), d->user_entry, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Mot de passe :"), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), d->pass_entry, 1, 2, 1, 1);
    gtk_box_append(GTK_BOX(box), grid);

    GtkWidget *btn_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(btn_box, GTK_ALIGN_END);
    GtkWidget *cancel_btn = gtk_button_new_with_label("Annuler");
    GtkWidget *ok_btn = gtk_button_new_with_label("Enregistrer");
    gtk_widget_add_css_class(ok_btn, "suggested-action");

    g_signal_connect(cancel_btn, "clicked", G_CALLBACK(on_proxy_cancel_clicked), d);
    g_signal_connect(ok_btn, "clicked", G_CALLBACK(on_proxy_save_clicked), d);

    gtk_box_append(GTK_BOX(btn_box), cancel_btn);
    gtk_box_append(GTK_BOX(btn_box), ok_btn);
    gtk_box_append(GTK_BOX(box), btn_box);

    gtk_window_present(GTK_WINDOW(d->dialog));
}

static void show_about_dialog(AppState *st) {
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Medias Downloader v1.2 (GTK4)");
    gtk_alert_dialog_set_detail(dlg,
        "Designed by Crius - coded by Gemini\n"
        "Licence : GPL-3.0-or-later\n"
        "Contact : lucky.asp.fuoc@mask.me");
    gtk_alert_dialog_show(dlg, GTK_WINDOW(st->window));
    g_object_unref(dlg);
}

// --- Pipeline chaîné d'installation des outils : [1/3] FFmpeg -> [2/3] Deno -> [3/3] yt-dlp ---
enum class ToolKind {
    FFMPEG,
    DENO,
    YTDLP
};

struct InstallBatchTask {
    AppState *st;
    SoupSession *session;
    ToolKind current;
    std::string dest_path;
};

static void run_next_install_step(InstallBatchTask *task);

static void finish_or_advance_install(InstallBatchTask *task) {
    if (task->current == ToolKind::FFMPEG) {
        task->current = ToolKind::DENO;
        run_next_install_step(task);
    } else if (task->current == ToolKind::DENO) {
        task->current = ToolKind::YTDLP;
        run_next_install_step(task);
    } else {
        append_log(task->st, "[OK] Tous les outils (ffmpeg, deno, yt-dlp) ont été traités.");
        set_busy(task->st, false);
        check_tools(task->st);
        g_object_unref(task->session);
        delete task;
    }
}

static void on_batch_asset_downloaded(GObject *source, GAsyncResult *res, gpointer user_data) {
    auto *task = static_cast<InstallBatchTask *>(user_data);
    GError *err = nullptr;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source), res, &err);
    if (!bytes) {
        append_log(task->st, std::string("[ERREUR Téléchargement] ") + (err ? err->message : "Erreur"));
        if (err) g_error_free(err);
        finish_or_advance_install(task);
        return;
    }

    gsize len = 0;
    const void *data = g_bytes_get_data(bytes, &len);
    g_file_set_contents(task->dest_path.c_str(), static_cast<const char *>(data), static_cast<gssize>(len), nullptr);
    g_bytes_unref(bytes);

    if (task->current == ToolKind::FFMPEG) {
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), "[1/3] Extraction FFmpeg...");
        const gchar *argv[] = {
            "tar", "-xJf", task->dest_path.c_str(), "--wildcards", "--strip-components=2",
            "-C", task->st->lib_dir.c_str(), "*/bin/ffmpeg", "*/bin/ffprobe", nullptr
        };
        gint status = 0;
        g_spawn_sync(nullptr, const_cast<gchar **>(argv), nullptr, G_SPAWN_SEARCH_PATH,
                     nullptr, nullptr, nullptr, nullptr, &status, nullptr);
        std::string ff = task->st->lib_dir + "/ffmpeg";
        std::string fp = task->st->lib_dir + "/ffprobe";
        chmod(ff.c_str(), 0755);
        chmod(fp.c_str(), 0755);
        unlink(task->dest_path.c_str());

        if (status == 0 && g_file_test(ff.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
            append_log(task->st, "[OK] FFmpeg installé dans " + task->st->lib_dir);
        } else {
            append_log(task->st, "[ERREUR] Échec de l'extraction de FFmpeg.");
        }
    } else if (task->current == ToolKind::DENO) {
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), "[2/3] Extraction Deno...");
        const gchar *argv[] = {
            "unzip", "-o", task->dest_path.c_str(), "deno", "-d", task->st->lib_dir.c_str(), nullptr
        };
        gint status = 0;
        g_spawn_sync(nullptr, const_cast<gchar **>(argv), nullptr, G_SPAWN_SEARCH_PATH,
                     nullptr, nullptr, nullptr, nullptr, &status, nullptr);
        std::string deno_bin = task->st->lib_dir + "/deno";
        chmod(deno_bin.c_str(), 0755);
        unlink(task->dest_path.c_str());

        if (status == 0 && g_file_test(deno_bin.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
            append_log(task->st, "[OK] Deno installé dans " + deno_bin);
        } else {
            append_log(task->st, "[ERREUR] Échec de l'extraction de Deno.");
        }
    } else {
        std::string final_path = task->st->lib_dir + "/yt-dlp";
        unlink(final_path.c_str());
        if (rename(task->dest_path.c_str(), final_path.c_str()) == 0) {
            chmod(final_path.c_str(), 0755);
            append_log(task->st, "[OK] yt-dlp installé dans " + final_path);
        } else {
            unlink(task->dest_path.c_str());
            append_log(task->st, "[ERREUR] Impossible de finaliser yt-dlp.");
        }
    }

    finish_or_advance_install(task);
}

static void on_batch_release_loaded(GObject *source, GAsyncResult *res, gpointer user_data) {
    auto *task = static_cast<InstallBatchTask *>(user_data);
    GError *err = nullptr;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source), res, &err);
    if (!bytes) {
        append_log(task->st, std::string("[ERREUR GitHub] ") + (err ? err->message : "Erreur inconnue"));
        if (err) g_error_free(err);
        finish_or_advance_install(task);
        return;
    }

    const char *suffix = (task->current == ToolKind::FFMPEG)
        ? "-linux64-gpl.tar.xz"
        : (task->current == ToolKind::DENO ? "deno-x86_64-unknown-linux-gnu.zip" : "yt-dlp_linux");

    gsize len = 0;
    const char *data = static_cast<const char *>(g_bytes_get_data(bytes, &len));
    JsonParser *parser = json_parser_new();
    std::string found_url, found_name;

    if (json_parser_load_from_data(parser, data, static_cast<gssize>(len), nullptr)) {
        JsonObject *root = json_node_get_object(json_parser_get_root(parser));
        JsonArray *assets = json_object_get_array_member(root, "assets");
        guint n = json_array_get_length(assets);
        for (guint i = 0; i < n; ++i) {
            JsonObject *obj = json_array_get_object_element(assets, i);
            const char *name = json_object_get_string_member(obj, "name");
            if (name && g_str_has_suffix(name, suffix)) {
                found_name = name;
                found_url = json_object_get_string_member(obj, "browser_download_url");
                break;
            }
        }
    }
    g_object_unref(parser);
    g_bytes_unref(bytes);

    if (found_url.empty()) {
        append_log(task->st, std::string("[ERREUR] Asset '") + suffix + "' introuvable sur GitHub.");
        finish_or_advance_install(task);
        return;
    }

    append_log(task->st, "Trouvé : " + found_name);
    if (task->current == ToolKind::FFMPEG || task->current == ToolKind::DENO) {
        gchar *tmp_dir = g_dir_make_tmp("tools_dl_XXXXXX", nullptr);
        task->dest_path = std::string(tmp_dir) + "/" + found_name;
        g_free(tmp_dir);
    } else {
        task->dest_path = task->st->lib_dir + "/yt-dlp.tmp";
    }

    const char *dl_label = (task->current == ToolKind::FFMPEG)
        ? "[1/3] Téléchargement FFmpeg..."
        : (task->current == ToolKind::DENO ? "[2/3] Téléchargement Deno..." : "[3/3] Téléchargement yt-dlp...");
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), dl_label);
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(task->st->progress_bar));

    SoupMessage *msg = soup_message_new("GET", found_url.c_str());
    soup_session_send_and_read_async(task->session, msg, G_PRIORITY_DEFAULT, nullptr,
                                     on_batch_asset_downloaded, task);
    g_object_unref(msg);
}

static void run_next_install_step(InstallBatchTask *task) {
    const char *api_url = nullptr;
    if (task->current == ToolKind::FFMPEG) {
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), "[1/3] Installation FFmpeg...");
        append_log(task->st, "[1/3] Recherche de FFmpeg-Builds sur GitHub...");
        api_url = "https://api.github.com/repos/BtbN/FFmpeg-Builds/releases/latest";
    } else if (task->current == ToolKind::DENO) {
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), "[2/3] Installation Deno...");
        append_log(task->st, "[2/3] Recherche de Deno (runtime JS / EJS) sur GitHub...");
        api_url = "https://api.github.com/repos/denoland/deno/releases/latest";
    } else {
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(task->st->progress_bar), "[3/3] Installation yt-dlp...");
        append_log(task->st, "[3/3] Recherche de yt-dlp sur GitHub...");
        api_url = "https://api.github.com/repos/yt-dlp/yt-dlp/releases/latest";
    }
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(task->st->progress_bar));
    SoupMessage *msg = soup_message_new("GET", api_url);
    soup_session_send_and_read_async(task->session, msg, G_PRIORITY_DEFAULT, nullptr,
                                     on_batch_release_loaded, task);
    g_object_unref(msg);
}

static void start_install_all_tools(AppState *st) {
    if (st->is_busy) return;
    g_mkdir_with_parents(st->lib_dir.c_str(), 0755);
    set_busy(st, true, "[1/3] Installation FFmpeg...");

    auto *task = new InstallBatchTask();
    task->st = st;
    task->session = create_soup_session(st);
    task->current = ToolKind::FFMPEG;
    run_next_install_step(task);
}

// --- Check URL asynchrone ---
static void on_check_url_finished(GObject *source, GAsyncResult *res, gpointer user_data) {
    auto *st = static_cast<AppState *>(user_data);
    GSubprocess *proc = G_SUBPROCESS(source);
    gchar *stdout_buf = nullptr;
    gchar *stderr_buf = nullptr;
    GError *err = nullptr;

    bool ok = g_subprocess_communicate_utf8_finish(proc, res, &stdout_buf, &stderr_buf, &err);
    int exit_status = g_subprocess_get_successful(proc) ? 0 : 1;

    if (!ok || exit_status != 0 || !stdout_buf) {
        append_log(st, std::string("[ERREUR Check URL] ") + (stderr_buf ? stderr_buf : (err ? err->message : "Échec")));
        if (err) g_error_free(err);
        g_free(stdout_buf);
        g_free(stderr_buf);
        set_busy(st, false);
        return;
    }

    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_data(parser, stdout_buf, -1, nullptr)) {
        append_log(st, "[ERREUR] Réponse JSON invalide de yt-dlp.");
        g_object_unref(parser);
        g_free(stdout_buf);
        g_free(stderr_buf);
        set_busy(st, false);
        return;
    }

    JsonObject *root = json_node_get_object(json_parser_get_root(parser));
    const char *title_c = json_object_has_member(root, "title")
        ? json_object_get_string_member(root, "title") : "Média";
    std::string title = title_c ? title_c : "Média";

    struct VidOpt { int h; int fps; std::string label; std::string val; };
    std::vector<VidOpt> vid_opts;
    std::set<std::string> seen;
    bool has_av1 = false;

    if (json_object_has_member(root, "formats")) {
        JsonArray *formats = json_object_get_array_member(root, "formats");
        guint n = json_array_get_length(formats);
        for (guint i = 0; i < n; ++i) {
            JsonObject *f = json_array_get_object_element(formats, i);
            std::string id = json_object_has_member(f, "format_id") && !json_object_get_null_member(f, "format_id")
                ? json_object_get_string_member(f, "format_id") : "";
            std::string vc = json_object_has_member(f, "vcodec") && !json_object_get_null_member(f, "vcodec")
                ? json_object_get_string_member(f, "vcodec") : "none";
            std::string ac = json_object_has_member(f, "acodec") && !json_object_get_null_member(f, "acodec")
                ? json_object_get_string_member(f, "acodec") : "none";
            std::string ext = json_object_has_member(f, "ext") && !json_object_get_null_member(f, "ext")
                ? json_object_get_string_member(f, "ext") : "";
            int h = json_object_has_member(f, "height") && !json_object_get_null_member(f, "height")
                ? static_cast<int>(json_object_get_int_member(f, "height")) : 0;
            int fps = json_object_has_member(f, "fps") && !json_object_get_null_member(f, "fps")
                ? static_cast<int>(json_object_get_double_member(f, "fps")) : 0;

            if (vc != "none" && vc.rfind("av01", 0) == 0 && id.find("sr") == std::string::npos) {
                has_av1 = true;
            }
            if (vc != "none" && h > 0 && id.find("sr") == std::string::npos) {
                std::string sc = vc.substr(0, vc.find('.'));
                bool muxed = (ac != "none");
                std::string key = std::to_string(h) + "_" + std::to_string(fps) + "_" + sc + "_" + (muxed ? "1" : "0");
                if (seen.count(key)) continue;
                seen.insert(key);

                std::string res = std::to_string(h) + "p" + (fps > 30 ? std::to_string(fps) : "");
                if (muxed) {
                    vid_opts.push_back({h, fps, "Vidéo " + res + " (" + sc + " / " + ext + ")", "video:" + id});
                } else {
                    vid_opts.push_back({h, fps, "Vidéo " + res + " (" + sc + " + meilleur audio)",
                                        "video:" + id + "+ba[acodec=opus]/" + id + "+ba/" + id});
                }
            }
        }
    }

    std::sort(vid_opts.begin(), vid_opts.end(), [](const VidOpt &a, const VidOpt &b) {
        return (a.h != b.h) ? (a.h > b.h) : (a.fps > b.fps);
    });

    st->formats.clear();
    if (has_av1) {
        st->formats.push_back({
            "Vidéo (Recommandé : Meilleur AV1 + Opus)",
            "video:bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b"
        });
    }
    st->formats.push_back({"Vidéo (Meilleure qualité disponible)", "video:bv*+ba/b"});
    st->formats.push_back({"Audio seul (Opus)", "audio:ba[acodec=opus]/ba/b"});
    for (const auto &o : vid_opts) {
        st->formats.push_back({o.label, o.val});
    }
    rebuild_format_dropdown(st);

    append_log(st, "[OK] \"" + title + "\" -> " + std::to_string(st->formats.size()) + " format(s) détecté(s).");
    g_object_unref(parser);
    g_free(stdout_buf);
    g_free(stderr_buf);
    set_busy(st, false);
}

static void start_check_url(AppState *st) {
    if (st->is_busy) return;
    std::string url = gtk_editable_get_text(GTK_EDITABLE(st->url_entry));
    if (url.empty()) {
        append_log(st, "[ATTENTION] Veuillez saisir une URL valide.");
        return;
    }
    std::string ytdlp = st->lib_dir + "/yt-dlp";
    if (!g_file_test(ytdlp.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
        append_log(st, "[ATTENTION] yt-dlp manquant dans ./lib. Cliquez sur Install tools.");
        return;
    }

    set_busy(st, true, "Analyse des formats...");
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(st->progress_bar));
    append_log(st, "Analyse des flux pour : " + url);

    std::vector<std::string> args = {ytdlp, "--dump-single-json", "--no-playlist", "--no-warnings"};
    append_ytdlp_base_args(st, args);
    args.push_back(url);

    std::vector<const char *> argv;
    for (const auto &a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    GError *err = nullptr;
    GSubprocess *proc = g_subprocess_newv(
        argv.data(),
        static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE),
        &err
    );
    if (!proc) {
        append_log(st, std::string("[ERREUR] ") + (err ? err->message : "Impossible de lancer yt-dlp"));
        if (err) g_error_free(err);
        set_busy(st, false);
        return;
    }
    g_subprocess_communicate_utf8_async(proc, nullptr, nullptr, on_check_url_finished, st);
    g_object_unref(proc);
}

// --- Téléchargement média avec progression ligne par ligne ---
struct DownloadContext {
    AppState *st;
    GSubprocess *proc;
    GDataInputStream *stdout_stream;
};

static void read_next_download_line(DownloadContext *ctx);

static void on_download_line_read(GObject *source, GAsyncResult *res, gpointer user_data) {
    auto *ctx = static_cast<DownloadContext *>(user_data);
    gsize len = 0;
    gchar *line = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(source), res, &len, nullptr);
    if (line) {
        std::string s(line);
        g_free(line);
        if (!s.empty()) {
            append_log(ctx->st, s);
            size_t dl_pos = s.find("[download]");
            size_t pct_pos = s.find('%', dl_pos != std::string::npos ? dl_pos : 0);
            if (dl_pos != std::string::npos && pct_pos != std::string::npos) {
                size_t num_start = pct_pos;
                while (num_start > dl_pos && (g_ascii_isdigit(s[num_start - 1]) || s[num_start - 1] == '.')) {
                    --num_start;
                }
                if (num_start < pct_pos) {
                    double pct = g_ascii_strtod(s.substr(num_start, pct_pos - num_start).c_str(), nullptr);
                    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ctx->st->progress_bar), pct / 100.0);
                    char lbl[64];
                    snprintf(lbl, sizeof(lbl), "Téléchargement : %.1f%%", pct);
                    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(ctx->st->progress_bar), lbl);
                }
            }
        }
        read_next_download_line(ctx);
        return;
    }

    g_subprocess_wait(ctx->proc, nullptr, nullptr);
    if (g_subprocess_get_successful(ctx->proc)) {
        append_log(ctx->st, "[OK] Média enregistré dans : " + ctx->st->medias_dir);
    } else {
        append_log(ctx->st, "[ERREUR] yt-dlp a échoué pendant le téléchargement.");
    }
    set_busy(ctx->st, false);
    g_object_unref(ctx->stdout_stream);
    g_object_unref(ctx->proc);
    delete ctx;
}

static void read_next_download_line(DownloadContext *ctx) {
    g_data_input_stream_read_line_async(ctx->stdout_stream, G_PRIORITY_DEFAULT, nullptr,
                                        on_download_line_read, ctx);
}

static void start_download(AppState *st) {
    if (st->is_busy) return;
    std::string url = gtk_editable_get_text(GTK_EDITABLE(st->url_entry));
    if (url.empty()) {
        append_log(st, "[ATTENTION] Veuillez saisir une URL valide.");
        return;
    }
    std::string ffmpeg = st->lib_dir + "/ffmpeg";
    std::string ytdlp = st->lib_dir + "/yt-dlp";
    if (!g_file_test(ffmpeg.c_str(), G_FILE_TEST_IS_EXECUTABLE) ||
        !g_file_test(ytdlp.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
        append_log(st, "[ATTENTION] ffmpeg ou yt-dlp manquant dans ./lib. Cliquez sur Install tools.");
        return;
    }

    g_mkdir_with_parents(st->medias_dir.c_str(), 0755);
    std::string out_tpl = st->medias_dir + "/%(title)s.%(ext)s";

    guint idx = gtk_drop_down_get_selected(GTK_DROP_DOWN(st->format_dropdown));
    if (idx >= st->formats.size()) idx = 0;
    const std::string &spec_full = st->formats[idx].value;
    const std::string &label = st->formats[idx].label;

    size_t colon = spec_full.find(':');
    std::string kind = (colon != std::string::npos) ? spec_full.substr(0, colon) : "video";
    std::string spec = (colon != std::string::npos) ? spec_full.substr(colon + 1) : "";

    std::vector<std::string> args = {ytdlp, "--newline", "--no-playlist", "--ffmpeg-location", st->lib_dir};
    append_ytdlp_base_args(st, args);

    if (kind == "audio") {
        append_log(st, "Téléchargement AUDIO (Opus) vers " + st->medias_dir + "...");
        args.push_back("-f");
        args.push_back(spec.empty() ? "ba[acodec=opus]/ba/b" : spec);
        args.push_back("-x");
        args.push_back("--audio-format");
        args.push_back("opus");
        args.push_back("--embed-metadata");
        args.push_back("-o");
        args.push_back(out_tpl);
        args.push_back(url);
    } else {
        append_log(st, "Téléchargement VIDÉO (" + label + ") vers " + st->medias_dir + "...");
        args.push_back("-f");
        args.push_back(spec.empty()
            ? "bv*[vcodec^=av01][format_id!*=sr]+ba[acodec=opus]/bv*[vcodec^=av01][format_id!*=sr]+ba/bv*+ba/b"
            : spec);
        args.push_back("--merge-output-format");
        args.push_back("mkv");
        args.push_back("-o");
        args.push_back(out_tpl);
        args.push_back(url);
    }

    std::vector<const char *> argv;
    for (const auto &a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);

    GError *err = nullptr;
    GSubprocess *proc = g_subprocess_newv(
        argv.data(),
        static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE),
        &err
    );
    if (!proc) {
        append_log(st, std::string("[ERREUR] ") + (err ? err->message : "Impossible de démarrer yt-dlp"));
        if (err) g_error_free(err);
        return;
    }

    set_busy(st, true, "Téléchargement en cours...");
    auto *ctx = new DownloadContext();
    ctx->st = st;
    ctx->proc = proc;
    ctx->stdout_stream = g_data_input_stream_new(g_subprocess_get_stdout_pipe(proc));
    read_next_download_line(ctx);
}

static void on_activate(GtkApplication *app, gpointer user_data) {
    auto *st = static_cast<AppState *>(user_data);

    install_embedded_icon_to_user_theme();
    GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    std::string user_icons = std::string(g_get_user_data_dir()) + "/icons";
    gtk_icon_theme_add_search_path(theme, user_icons.c_str());
    gtk_icon_theme_add_resource_path(theme, "/fr/local/medias_downloader_gtk");
    gtk_window_set_default_icon_name("medias_downloader_gtk");

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        "button.dl-primary { background: #e62117; color: #ffffff; font-weight: bold; }"
        "button.dl-primary:hover { background: #ff2b20; }"
    );
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    st->window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(st->window), "Medias Downloader (GTK4)");
    gtk_window_set_icon_name(GTK_WINDOW(st->window), "medias_downloader_gtk");
    gtk_window_set_default_size(GTK_WINDOW(st->window), 720, 500);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(root, 14);
    gtk_widget_set_margin_bottom(root, 14);
    gtk_widget_set_margin_start(root, 14);
    gtk_widget_set_margin_end(root, 14);
    gtk_window_set_child(GTK_WINDOW(st->window), root);

    // En-tête : icône + titre uniquement
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *logo = gtk_image_new_from_resource("/fr/local/medias_downloader_gtk/icon.png");
    gtk_image_set_pixel_size(GTK_IMAGE(logo), 32);
    GtkWidget *title = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(title), "<b>Medias Downloader</b> — yt-dlp &amp; FFmpeg (AV1 + Opus)");
    gtk_widget_set_hexpand(title, TRUE);
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(header), logo);
    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(root), header);

    // URL
    GtkWidget *url_lbl = gtk_label_new("URL du média :");
    gtk_widget_set_halign(url_lbl, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(root), url_lbl);

    GtkWidget *url_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    st->url_entry = gtk_entry_new();
    gtk_widget_set_hexpand(st->url_entry, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(st->url_entry), "https://www.youtube.com/watch?v=...");
    st->check_url_btn = gtk_button_new_with_label("Check URL");

    g_signal_connect_swapped(st->check_url_btn, "clicked", G_CALLBACK(start_check_url), st);
    g_signal_connect_swapped(st->url_entry, "changed", G_CALLBACK(+[](AppState *s) {
        if (s->formats.size() > 2) reset_default_formats(s);
    }), st);

    gtk_box_append(GTK_BOX(url_row), st->url_entry);
    gtk_box_append(GTK_BOX(url_row), st->check_url_btn);
    gtk_box_append(GTK_BOX(root), url_row);

    // Format
    GtkWidget *fmt_lbl = gtk_label_new("Format / Qualité :");
    gtk_widget_set_halign(fmt_lbl, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(root), fmt_lbl);

    st->format_dropdown = gtk_drop_down_new(nullptr, nullptr);
    reset_default_formats(st);
    gtk_box_append(GTK_BOX(root), st->format_dropdown);

    // Barre d'outils redescendue : Install tools | Check tools | Shortcut | Proxy | À propos
    GtkWidget *tools_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_set_homogeneous(GTK_BOX(tools_row), TRUE);

    st->install_tools_btn = gtk_button_new_with_label("Install tools");
    gtk_widget_set_tooltip_text(st->install_tools_btn, "Télécharger et installer FFmpeg, Deno et yt-dlp dans ./lib");
    st->check_tools_btn = gtk_button_new_with_label("Check tools");
    st->shortcut_btn = gtk_button_new_with_label("Shortcut");
    gtk_widget_set_tooltip_text(st->shortcut_btn, "Installer l'icône et créer le fichier .desktop dans le menu");
    st->proxy_btn = gtk_button_new_with_label("Proxy");
    st->about_btn = gtk_button_new_with_label("À propos");
    update_proxy_button(st);

    g_signal_connect_swapped(st->install_tools_btn, "clicked", G_CALLBACK(start_install_all_tools), st);
    g_signal_connect_swapped(st->check_tools_btn, "clicked", G_CALLBACK(check_tools), st);
    g_signal_connect_swapped(st->shortcut_btn, "clicked", G_CALLBACK(create_desktop_entry), st);
    g_signal_connect_swapped(st->proxy_btn, "clicked", G_CALLBACK(open_proxy_dialog), st);
    g_signal_connect_swapped(st->about_btn, "clicked", G_CALLBACK(show_about_dialog), st);

    gtk_box_append(GTK_BOX(tools_row), st->install_tools_btn);
    gtk_box_append(GTK_BOX(tools_row), st->check_tools_btn);
    gtk_box_append(GTK_BOX(tools_row), st->shortcut_btn);
    gtk_box_append(GTK_BOX(tools_row), st->proxy_btn);
    gtk_box_append(GTK_BOX(tools_row), st->about_btn);
    gtk_box_append(GTK_BOX(root), tools_row);

    // Barre de progression
    st->progress_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(st->progress_bar), TRUE);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(st->progress_bar), "Prêt");
    gtk_box_append(GTK_BOX(root), st->progress_bar);

    // Logs
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    st->log_view = GTK_TEXT_VIEW(gtk_text_view_new());
    gtk_text_view_set_editable(st->log_view, FALSE);
    gtk_text_view_set_cursor_visible(st->log_view, FALSE);
    gtk_text_view_set_monospace(st->log_view, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(st->log_view));
    gtk_box_append(GTK_BOX(root), scroll);

    // Bouton Télécharger
    st->download_btn = gtk_button_new_with_label("Télécharger média");
    gtk_widget_set_size_request(st->download_btn, -1, 40);
    gtk_widget_add_css_class(st->download_btn, "dl-primary");
    g_signal_connect_swapped(st->download_btn, "clicked", G_CALLBACK(start_download), st);
    gtk_box_append(GTK_BOX(root), st->download_btn);

    gtk_window_present(GTK_WINDOW(st->window));
    check_tools(st);
}

int main(int argc, char *argv[]) {
    AppState state;
    state.exe_path = get_executable_path();
    state.app_dir = get_dirname(state.exe_path);
    state.lib_dir = state.app_dir + "/lib";

    const char *dl = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    state.medias_dir = dl ? dl : (std::string(g_get_home_dir()) + "/Downloads");
    state.config_file = std::string(g_get_user_config_dir()) + "/medias_downloader/settings.ini";

    std::string new_path = state.lib_dir + ":" + (getenv("PATH") ? getenv("PATH") : "");
    setenv("PATH", new_path.c_str(), 1);

    load_proxy_config(&state);

    GtkApplication *app = gtk_application_new("fr.local.medias_downloader_gtk", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &state);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
