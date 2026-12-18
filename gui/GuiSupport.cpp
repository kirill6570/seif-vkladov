#include "GuiSupport.h"
#include <charconv>
#include <fstream>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>

using namespace std;

GtkWidget* textLabel(const string& text, const char* style) {
    GtkWidget* label = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    if (style) {
        gtk_style_context_add_class(gtk_widget_get_style_context(label), style);
    }
    return label;
}

GtkWidget* verticalBox(int spacing) {
    return gtk_box_new(GTK_ORIENTATION_VERTICAL, spacing);
}

void setMargins(GtkWidget* widget, int value) {
    gtk_widget_set_margin_start(widget, value);
    gtk_widget_set_margin_end(widget, value);
    gtk_widget_set_margin_top(widget, value);
    gtk_widget_set_margin_bottom(widget, value);
}

string userErrorMessage(const string& text) {
    for (const string& prefix : {string("SESSION_EXPIRED: "), string("MFA_REQUIRED: ")}) {
        if (text.rfind(prefix, 0) == 0)
            return text.substr(prefix.size());
    }
    if (text.rfind("filesystem error:", 0) == 0) {
        return "Не удалось выполнить операцию с файлом. Проверьте доступ к файлам и свободное "
               "место.";
    }
    for (unsigned char c : text) {
        if (c == 0xd0 || c == 0xd1)
            return text;
    }
    return "Не удалось выполнить операцию. Проверьте введённые данные и повторите попытку.";
}

void notify(GtkWindow* parent, const string& text, bool error) {
    const string message = error ? userErrorMessage(text) : text;
    GtkWidget* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL,
                                               error ? GTK_MESSAGE_ERROR : GTK_MESSAGE_INFO,
                                               GTK_BUTTONS_NONE, "%s", message.c_str());
    GtkWidget* area = gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog));
    GList* labels = gtk_container_get_children(GTK_CONTAINER(area));
    for (GList* item = labels; item; item = item->next) {
        if (GTK_IS_LABEL(item->data)) {
            gtk_label_set_line_wrap(GTK_LABEL(item->data), true);
            gtk_label_set_max_width_chars(GTK_LABEL(item->data), 60);
        }
    }
    g_list_free(labels);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Закрыть", GTK_RESPONSE_CLOSE);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

bool confirm(GtkWindow* parent, const string& text) {
    GtkWidget* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                               GTK_BUTTONS_NONE, "%s", text.c_str());
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Нет", GTK_RESPONSE_NO, "Да", GTK_RESPONSE_YES,
                           nullptr);
    bool accepted = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_YES;
    gtk_widget_destroy(dialog);
    return accepted;
}

uint64_t readUnsigned(GtkWidget* entry, const string& name) {
    string text = gtk_entry_get_text(GTK_ENTRY(entry));
    uint64_t value = 0;
    auto result = from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || result.ec != errc() || result.ptr != text.data() + text.size()) {
        throw runtime_error(name + ": введите целое неотрицательное число.");
    }
    return value;
}

uint64_t readDecimal(GtkWidget* entry, const string& name) {
    string text = gtk_entry_get_text(GTK_ENTRY(entry));
    size_t separator = text.find_first_of(",.");
    string whole = text.substr(0, separator);
    string fraction = separator == string::npos ? "" : text.substr(separator + 1);
    auto digits = [](const string& value) {
        return value.find_first_not_of("0123456789") == string::npos;
    };
    if (whole.empty() || (separator != string::npos && fraction.empty()) || !digits(whole) ||
        !digits(fraction) || fraction.size() > 2 || whole.size() > 11) {
        throw runtime_error(name + ": введите число с точностью до двух знаков после запятой.");
    }
    while (fraction.size() < 2)
        fraction += '0';
    return stoull(whole) * 100 + stoull(fraction);
}

string money(uint64_t kopecks) {
    ostringstream out;
    out << kopecks / 100 << ',' << setfill('0') << setw(2) << kopecks % 100;
    return out.str();
}

string currentStamp() {
    time_t now = time(nullptr);
    tm local{};
    localtime_r(&now, &local);
    char buffer[80];
    strftime(buffer, sizeof(buffer), "%d.%m.%Y %H:%M:%S %z", &local);
    return buffer;
}

namespace {
GtkCssProvider* themeOverlay = nullptr;
bool darkTheme = false;

filesystem::path themeFile() {
    return filesystem::path(g_get_user_config_dir()) / "bankvault" / "theme";
}

void applyTheme(bool dark) {
    darkTheme = dark;
    const char* css = R"CSS(
        window, dialog, .background { background: #1d192d; color: #ebe5fa; }
        headerbar, .titlebar { background: #2d2345; color: #eee8ff; border-color: #493b60; }
        .brand, .title, .secure { color: #d2bdff; }
        .muted { color: #c2b4d9; }
        .topbar, .deposit-list { border-color: #51416c; }
        .portfolio-card, .dialog-card, .status { background: #302547; color: #eee8ff; border-color: #51416c; }
        button, entry { background: #382b50; color: #f3eaff; border-color: #675481; }
        button:hover { background: #4d396c; }
        button:disabled { background: #332941; color: #aba0b9; }
        textview, textview text { background: #272036; color: #f0e9ff; }
        treeview.view { background: #272036; color: #f0e9ff; }
        treeview.view:selected { background: #59418a; color: white; }
        treeview header button { background: #3c2f55; color: #eee8ff; }
        menu, menu.background { background: #ffffff; color: #171324; }
        menu menuitem, menu menuitem label { color: #171324; background: #ffffff; }
        menu menuitem:hover, menu menuitem:hover label { color: #171324; background: #e5dcfa; }
        menu menuitem:disabled, menu menuitem:disabled label { color: #706a79; }
        combobox popover, combobox popover.background { background: #ffffff; color: #171324; }
        combobox popover modelbutton, combobox popover modelbutton label { color: #171324; background: #ffffff; }
        combobox popover modelbutton:hover, combobox popover modelbutton:hover label { color: #171324; background: #e5dcfa; }
    )CSS";
    if (themeOverlay) {
        gtk_css_provider_load_from_data(themeOverlay, dark ? css : "", -1, nullptr);
    }
}
}

GtkWidget* themeSwitch() {
    GtkWidget* button =
        gtk_toggle_button_new_with_label(darkTheme ? "Тёмная тема" : "Светлая тема");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), darkTheme);
    g_signal_connect(button, "toggled", G_CALLBACK(+[](GtkToggleButton* toggle, gpointer) {
                         bool dark = gtk_toggle_button_get_active(toggle);
                         applyTheme(dark);
                         gtk_button_set_label(GTK_BUTTON(toggle),
                                              dark ? "Тёмная тема" : "Светлая тема");
                         error_code error;
                         auto file = themeFile();
                         filesystem::create_directories(file.parent_path(), error);
                         if (!error)
                             ofstream(file) << (dark ? "dark" : "light");
                     }),
                     nullptr);
    gtk_widget_set_tooltip_text(button, "Переключить светлую и тёмную тему");
    return button;
}

void installAppearance() {
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", false,
                 "gtk-theme-name", "Adwaita", nullptr);
    const char* css = R"CSS(
        * { font-family: "DejaVu Sans"; font-size: 13px; }
        window, dialog, .background { background: #efedfa; color: #211d44; }
        headerbar, .titlebar { background: #e3def8; color: #281e51; border-color: #d5cdf2; box-shadow: none; }
        .brand { font-size: 29px; font-weight: bold; color: #5037ae; }
        .title { font-size: 23px; font-weight: bold; color: #302060; }
        .muted { color: #5d557c; }
        .secure { color: #5841a2; font-weight: bold; }
        .topbar { border-bottom: 1px solid #d1c6f0; padding: 10px 0; }
        .sidebar { background: #352275; padding: 16px; border-radius: 0 18px 0 0; }
        .sidebar label { color: #eee8ff; font-weight: bold; font-size: 11px; }
        button { background: #f7f3ff; color: #37236d; border: 1px solid #d8cdf5;
                 padding: 8px 13px; border-radius: 9px; box-shadow: none; text-shadow: none; }
        button:hover { background: #e8ddff; }
        button:disabled { color: #6d6583; background: #e9e5f4; }
        button:focus { outline: 2px solid #7654db; outline-offset: -3px; }
        .sidebar button { background: #48338a; color: #fff; border-color: #6753a9; }
        .sidebar button:hover { background: #6045ad; }
        .sidebar button:disabled { color: #c1b4db; background: #403174; }
        .sidebar button:disabled label { color: #c1b4db; font-weight: normal; }
        .sidebar button.create-db:not(:disabled) { background: #7257cb; border-color: #b9a6ff; }
        .sidebar button.create-db:not(:disabled) label { color: white; }
        button.suggested-action { background: #5636ba; border-color: #5636ba; color: white; font-weight: bold; }
        button.suggested-action:hover { background: #452796; }
        button.destructive-action { background: #a22e60; border-color: #a22e60; color: white; }
        .portfolio-card, .dialog-card { background: #e4dafb; border: 1px solid #d4c4f5;
                                       border-radius: 16px; padding: 16px; }
        .status { background: #e0d8f8; color: #362366; border-radius: 9px; padding: 11px; }
        entry { background: #fbf9ff; color: #211d44; border: 1px solid #b8a6e5; padding: 9px; border-radius: 9px; }
        entry:focus { border-color: #6743c6; box-shadow: inset 0 0 0 1px #6743c6; }
        checkbutton check { background: #ffffff; color: #241447; border: 1px solid #7354b5; }
        checkbutton check:checked { background: #6941c6; color: #ffffff; border-color: #6941c6; }
        textview, textview text { background: #fbf9ff; color: #211d44; }
        treeview.view { background: #f9f6ff; color: #211d44; -GtkTreeView-vertical-separator: 16; }
        treeview.view:selected { background: #d5c3ff; color: #27135f; }
        treeview header button { background: #ded2fc; font-weight: bold; padding: 10px 8px; border-radius: 0; }
        .deposit-list { border: 1px solid #d5c8f0; border-radius: 10px; }
    )CSS";
    GtkCssProvider* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, css, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                              GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    themeOverlay = gtk_css_provider_new();
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                              GTK_STYLE_PROVIDER(themeOverlay),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    g_object_unref(themeOverlay);
    string preference;
    ifstream(themeFile()) >> preference;
    applyTheme(preference == "dark");
}

void captureWidget(GtkWidget* widget, const filesystem::path& file) {
    while (gtk_events_pending()) {
        gtk_main_iteration();
    }
    int width = gtk_widget_get_allocated_width(widget);
    int height = gtk_widget_get_allocated_height(widget);
    GdkPixbuf* image =
        gdk_pixbuf_get_from_window(gtk_widget_get_window(widget), 0, 0, width, height);
    if (!image) {
        throw runtime_error("Не удалось получить снимок окна.");
    }
    filesystem::create_directories(file.parent_path());
    GError* error = nullptr;
    bool saved = gdk_pixbuf_save(image, file.c_str(), "png", &error, nullptr);
    g_object_unref(image);
    if (!saved) {
        string message = error ? error->message : "Ошибка записи PNG.";
        g_clear_error(&error);
        throw runtime_error(message);
    }
}
