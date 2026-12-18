#include "SecurityDialogs.h"
#include "GuiSupport.h"
#include "CredentialRules.h"
#include "SecretGuard.h"
#include "SecurityTools.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
using namespace std;

optional<string> askSecret(GtkWindow* parent, const string& title, const string& explanation,
                           bool repeat, bool code) {
    GtkWidget* dialog = gtk_dialog_new_with_buttons(title.c_str(), parent, GTK_DIALOG_MODAL,
                                                    "Отмена", GTK_RESPONSE_CANCEL, "Продолжить",
                                                    GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 510, 1);
    auto* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(box, 22);
    gtk_box_set_spacing(GTK_BOX(box), 12);
    auto* label = textLabel(explanation);
    gtk_label_set_line_wrap(GTK_LABEL(label), true);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
    gtk_box_pack_start(GTK_BOX(box), label, false, false, 0);
    auto* first = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(first), code);
    gtk_entry_set_max_length(GTK_ENTRY(first), code ? 6 : repeat ? 16 : 256);
    gtk_entry_set_activates_default(GTK_ENTRY(first), true);
    gtk_box_pack_start(GTK_BOX(box), first, false, false, 0);
    if (code)
        gtk_entry_set_input_purpose(GTK_ENTRY(first), GTK_INPUT_PURPOSE_DIGITS);
    GtkWidget* second = nullptr;
    if (repeat) {
        gtk_box_pack_start(GTK_BOX(box), textLabel("Повторите пароль"), false, false, 0);
        second = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(second), false);
        gtk_entry_set_max_length(GTK_ENTRY(second), 16);
        gtk_entry_set_activates_default(GTK_ENTRY(second), true);
        gtk_box_pack_start(GTK_BOX(box), second, false, false, 0);
    }
    if (!code) {
        auto* reveal = gtk_check_button_new_with_label("Показать пароль");
        g_object_set_data(G_OBJECT(reveal), "first", first);
        g_object_set_data(G_OBJECT(reveal), "second", second);
        g_signal_connect(reveal, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer) {
                             bool yes = gtk_toggle_button_get_active(b);
                             gtk_entry_set_visibility(
                                 GTK_ENTRY(g_object_get_data(G_OBJECT(b), "first")), yes);
                             auto* second = g_object_get_data(G_OBJECT(b), "second");
                             if (second)
                                 gtk_entry_set_visibility(GTK_ENTRY(second), yes);
                         }),
                         nullptr);
        gtk_box_pack_start(GTK_BOX(box), reveal, false, false, 0);
    }
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_widget_show_all(dialog);
    optional<string> result;
    while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        string value = gtk_entry_get_text(GTK_ENTRY(first));
        SecretGuard guard(value);
        try {
            if (value.empty())
                throw runtime_error("Заполните поле.");
            if (code &&
                (value.size() != 6 || value.find_first_not_of("0123456789") != string::npos))
                throw runtime_error("Введите шесть цифр.");
            if (repeat) {
                validateNewPassword(value);
                if (value != gtk_entry_get_text(GTK_ENTRY(second)))
                    throw runtime_error("Пароли не совпадают.");
            }
            result = value;
            break;
        } catch (const exception& e) {
            notify(GTK_WINDOW(dialog), e.what(), true);
        }
    }
    gtk_entry_set_text(GTK_ENTRY(first), "");
    if (second)
        gtk_entry_set_text(GTK_ENTRY(second), "");
    gtk_widget_destroy(dialog);
    return result;
}

void authenticateWithCode(DesktopSession& client, GtkWindow* parent) {
    try {
        client.authenticate();
        return;
    } catch (const exception& e) {
        if (string(e.what()).find("MFA_REQUIRED:") != 0)
            throw;
    }
    for (;;) {
        auto code = askSecret(
            parent, "Подтверждение входа",
            "Откройте приложение с кодами подтверждения на телефоне и введите шесть цифр.", false,
            true);
        if (!code)
            throw runtime_error("Вход отменён.");
        SecretGuard guard(*code);
        try {
            client.authenticate(*code);
            return;
        } catch (const exception& e) {
            if (string(e.what()).find("MFA_REQUIRED:") != 0)
                throw;
            notify(parent, "Неверный или уже использованный код. Дождитесь нового кода.", true);
        }
    }
}

bool confirmIdentity(DesktopSession& client, GtkWindow* parent) {
    auto secret = askSecret(parent, "Подтверждение действия",
                            "Введите текущий пароль для подтверждения действия.");
    if (!secret)
        return false;
    SecretGuard guard(*secret);
    client.confirmPassword(*secret);
    return true;
}

void showSecurityText(GtkWindow* parent, const string& title, const vector<string>& entries) {
    GtkWidget* dialog = gtk_dialog_new_with_buttons(title.c_str(), parent, GTK_DIALOG_MODAL,
                                                    "Закрыть", GTK_RESPONSE_CLOSE, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 850, 650);
    auto* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(box, 18);
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    auto* view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), false);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), false);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 16);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(view), 16);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(view), 16);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(view), 16);
    string text;
    for (const auto& e : entries) {
        if (!text.empty())
            text += "\n\n────────────────────────────────\n\n";
        text += e;
    }
    if (text.empty())
        text = "Записей пока нет.";
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), text.c_str(),
                             text.size());
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), scroll, true, true, 0);
    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

namespace {
struct PrintData {
    string text;
    string watermark;
    PangoLayout* layout = nullptr;
};
}

void exportStatementPdf(const filesystem::path& path, const string& text) {
    filesystem::path temp =
        path.parent_path() / (".statement-" + security::hex(randomBytes(16)) + ".pdf");

    struct TempFile {
        filesystem::path path;

        ~TempFile() {
            error_code error;
            filesystem::remove(path, error);
        }
    } cleanup{temp};

    security::write(temp, "");
    auto begin = text.find("Выгружено:");
    auto end = begin == string::npos ? string::npos : text.find('\n', begin);
    PrintData data{text, begin == string::npos ? string() : text.substr(begin, end - begin)};
    auto* operation = gtk_print_operation_new();
    gtk_print_operation_set_export_filename(operation, temp.c_str());
    auto* page = gtk_page_setup_new();
    auto* paper = gtk_paper_size_new(GTK_PAPER_NAME_A4);
    gtk_page_setup_set_paper_size(page, paper);
    gtk_paper_size_free(paper);
    for (auto setter : {gtk_page_setup_set_top_margin, gtk_page_setup_set_bottom_margin,
                        gtk_page_setup_set_left_margin, gtk_page_setup_set_right_margin})
        setter(page, 20, GTK_UNIT_MM);
    gtk_print_operation_set_default_page_setup(operation, page);
    g_object_unref(page);
    g_signal_connect(
        operation, "begin-print",
        G_CALLBACK(+[](GtkPrintOperation* op, GtkPrintContext* context, gpointer value) {
            auto* d = static_cast<PrintData*>(value);
            d->layout = gtk_print_context_create_pango_layout(context);
            auto* font = pango_font_description_from_string("DejaVu Sans 11");
            pango_layout_set_font_description(d->layout, font);
            pango_font_description_free(font);
            pango_layout_set_width(d->layout, gtk_print_context_get_width(context) * PANGO_SCALE);
            pango_layout_set_wrap(d->layout, PANGO_WRAP_WORD_CHAR);
            pango_layout_set_spacing(d->layout, 5 * PANGO_SCALE);
            pango_layout_set_text(d->layout, d->text.c_str(), -1);
            int height = 0;
            pango_layout_get_size(d->layout, nullptr, &height);
            gtk_print_operation_set_n_pages(
                op, max(1, static_cast<int>(ceil(height / double(PANGO_SCALE) /
                                                 gtk_print_context_get_height(context)))));
        }),
        &data);
    g_signal_connect(
        operation, "draw-page",
        G_CALLBACK(+[](GtkPrintOperation*, GtkPrintContext* context, int number, gpointer value) {
            auto* d = static_cast<PrintData*>(value);
            auto* cr = gtk_print_context_get_cairo_context(context);
            double width = gtk_print_context_get_width(context);
            double height = gtk_print_context_get_height(context);
            if (!d->watermark.empty()) {
                auto* mark = gtk_print_context_create_pango_layout(context);
                auto* font = pango_font_description_from_string("DejaVu Sans 12");
                pango_layout_set_font_description(mark, font);
                pango_font_description_free(font);
                pango_layout_set_width(mark, width * PANGO_SCALE);
                pango_layout_set_wrap(mark, PANGO_WRAP_WORD_CHAR);
                pango_layout_set_alignment(mark, PANGO_ALIGN_CENTER);
                pango_layout_set_text(mark, d->watermark.c_str(), -1);
                cairo_save(cr);
                cairo_translate(cr, 0, height * 0.55);
                cairo_rotate(cr, -0.25);
                cairo_set_source_rgba(cr, 0.25, 0.25, 0.3, 0.14);
                pango_cairo_show_layout(cr, mark);
                cairo_restore(cr);
                g_object_unref(mark);
            }
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_rectangle(cr, 0, 0, width, height);
            cairo_clip(cr);
            cairo_move_to(cr, 0, -number * height);
            pango_cairo_show_layout(cr, d->layout);
        }),
        &data);
    GError* error = nullptr;
    auto result =
        gtk_print_operation_run(operation, GTK_PRINT_OPERATION_ACTION_EXPORT, nullptr, &error);
    if (data.layout)
        g_object_unref(data.layout);
    g_object_unref(operation);
    if (result == GTK_PRINT_OPERATION_RESULT_ERROR) {
        string message = error ? error->message : "Не удалось создать PDF.";
        if (error)
            g_error_free(error);
        throw runtime_error(message);
    }
    security::write(path, security::read(temp));
}
