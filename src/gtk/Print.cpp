#include "Print.h"
#include "Preferences.h"
#include "Scintilla.h"
#include "ScintillaWidget.h"
#include <array>
#include "../EditorHistory.h"
#include "ScintillaStructures.h"
#include <vector>

namespace
{
// FormatRange lays out entire display lines. A separate document keeps text outside
// a partial-line selection off the page and leaves the active document untouched.
struct SelectionDocument
{
    GtkWidget* window{};
    Scintilla::ScintillaCall editor;

    void prepare(Scintilla::ScintillaCall& source)
    {
        window = gtk_offscreen_window_new();
        auto* widget = scintilla_object_new();
        gtk_container_add(GTK_CONTAINER(window), widget);
        gtk_widget_show_all(window);
        auto* sci = SCINTILLA_OBJECT(widget);
        editor.SetFnPtr(reinterpret_cast<Scintilla::FunctionDirect>(
            scintilla_object_send_message(sci, SCI_GETDIRECTSTATUSFUNCTION, 0, 0)),
            scintilla_object_send_message(sci, SCI_GETDIRECTPOINTER, 0, 0));
        editor.SetCodePage(SC_CP_UTF8);
        std::array<bool, 256> copied{};
        for (int i = 0; i < source.Selections(); ++i)
        {
            auto start = source.SelectionNStart(i), end = source.SelectionNEnd(i);
            if (start == end) continue;
            if (editor.Length()) editor.AppendText(1, "\n");
            auto offset = editor.Length();
            auto text = source.StringOfRange({start, end});
            editor.AppendText(text.size(), text.data());
            editor.StartStyling(offset, 0);
            for (auto pos = start; pos < end;)
            {
                const auto style = static_cast<unsigned char>(source.StyleIndexAt(pos));
                if (!copied[style])
                {
                    editor.StyleSetFont(style, source.StyleGetFont(style).c_str());
                    editor.StyleSetSizeFractional(style, source.StyleGetSizeFractional(style));
                    editor.StyleSetWeight(style, source.StyleGetWeight(style));
                    editor.StyleSetItalic(style, source.StyleGetItalic(style));
                    editor.StyleSetUnderline(style, source.StyleGetUnderline(style));
                    copied[style] = true;
                }
                auto next = pos + 1;
                while (next < end && source.StyleIndexAt(next) == style) ++next;
                editor.SetStyling(next - pos, style);
                pos = next;
            }
        }
        editor.SetTabWidth(source.TabWidth());
        editor.SetPrintColourMode(Scintilla::PrintOption::BlackOnWhite);
    }

    ~SelectionDocument() { if (window) gtk_widget_destroy(window); }
};

struct PrintJob
{
    Scintilla::ScintillaCall& editor;
    const char* title;
    std::vector<Scintilla::Position> pages;
    Scintilla::Position end;
    bool tooSmall = false;
    SelectionDocument selection;

    Scintilla::Position format(GtkPrintContext* context, Scintilla::Position start, bool draw)
    {
        auto* cr = gtk_print_context_get_cairo_context(context);
        int width = static_cast<int>(gtk_print_context_get_width(context));
        int height = static_cast<int>(gtk_print_context_get_height(context));
        Scintilla::RangeToFormatFull range{cr, cr, {0, 20, width, height - 20}, {0, 0, width, height}, {start, end}};
        cairo_save(cr);
        auto& view = selection.window ? selection.editor : editor;
        auto next = view.FormatRangeFull(draw, &range);
        cairo_restore(cr);
        return next;
    }

    void label(GtkPrintContext* context, const char* text, double y)
    {
        auto* layout = gtk_print_context_create_pango_layout(context);
        auto* font = pango_font_description_from_string("Sans 9");
        pango_layout_set_font_description(layout, font);
        pango_font_description_free(font);
        pango_layout_set_width(layout, gtk_print_context_get_width(context) * PANGO_SCALE);
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_MIDDLE);
        pango_layout_set_text(layout, text, -1);
        auto* cr = gtk_print_context_get_cairo_context(context);
        cairo_set_source_rgb(cr, 0.18, 0.18, 0.18);
        cairo_move_to(cr, 0, y);
        pango_cairo_show_layout(cr, layout);
        g_object_unref(layout);
    }
};
}

GtkPrintOperationResult printDocument(GtkWindow* parent, Scintilla::ScintillaCall& editor, const char* title,
    const char* exportPath, GError** error, bool quickPrint)
{
    auto* operation = gtk_print_operation_new();
    auto* setup = Preferences::get().pageSetup();
    gtk_print_operation_set_default_page_setup(operation, setup);
    g_object_unref(setup);
    gtk_print_operation_set_job_name(operation, title);
    gtk_print_operation_set_unit(operation, GTK_UNIT_POINTS);
    gtk_print_operation_set_support_selection(operation, TRUE);
    gtk_print_operation_set_has_selection(operation, !editor.SelectionEmpty());
    auto* settings = gtk_print_settings_new();
    gtk_print_settings_set_print_pages(settings, editor.SelectionEmpty() ? GTK_PRINT_PAGES_ALL : GTK_PRINT_PAGES_SELECTION);
    gtk_print_operation_set_print_settings(operation, settings);
    g_object_unref(settings);
    gtk_print_operation_set_embed_page_setup(operation, TRUE);
    if (exportPath)
        gtk_print_operation_set_export_filename(operation, exportPath);

    PrintJob job{editor, title, {}, editor.Length()};
    auto previous = editor.PrintColourMode();
    editor.SetPrintColourMode(Scintilla::PrintOption::BlackOnWhite);
    g_signal_connect(operation, "begin-print", G_CALLBACK(+[](GtkPrintOperation* operation, GtkPrintContext* context, gpointer data) {
        auto& job = *static_cast<PrintJob*>(data);
        Scintilla::Position start = 0;
        auto* settings = gtk_print_operation_get_print_settings(operation);
        if (settings && gtk_print_settings_get_print_pages(settings) == GTK_PRINT_PAGES_SELECTION)
        {
            job.selection.prepare(job.editor);
            job.end = job.selection.editor.Length();
        }
        do
        {
            job.pages.push_back(start);
            auto next = job.format(context, start, false);
            if (next <= start && start < job.end)
            {
                job.tooSmall = true;
                gtk_print_operation_cancel(operation);
                break;
            }
            start = next;
        } while (start < job.end);
        gtk_print_operation_set_n_pages(operation, job.pages.size());
    }), &job);
    g_signal_connect(operation, "draw-page", G_CALLBACK(+[](GtkPrintOperation*, GtkPrintContext* context, gint page, gpointer data) {
        auto& job = *static_cast<PrintJob*>(data);
        job.label(context, job.title, 0);
        job.format(context, job.pages[page], true);
        auto footer = std::to_string(page + 1) + " / " + std::to_string(job.pages.size());
        job.label(context, footer.c_str(), gtk_print_context_get_height(context) - 16);
    }), &job);
    auto result = gtk_print_operation_run(operation, exportPath ? GTK_PRINT_OPERATION_ACTION_EXPORT :
        quickPrint ? GTK_PRINT_OPERATION_ACTION_PRINT : GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent, error);
    editor.SetPrintColourMode(previous);
    g_object_unref(operation);
    if (job.tooSmall && result != GTK_PRINT_OPERATION_RESULT_ERROR)
    {
        g_set_error_literal(error, GTK_PRINT_ERROR, GTK_PRINT_ERROR_GENERAL, "The printable area is too small for a line of text.");
        return GTK_PRINT_OPERATION_RESULT_ERROR;
    }
    return result;
}
