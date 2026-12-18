/*
 * GTK 3 dashboard for the pipeline simulator.
 *
 *   cpu-sim [program.asm] [--run N] [--screenshot out.png]
 *
 * --run steps N cycles at start; --screenshot saves the window as a PNG and quits.
 */
#include "cpu.h"
#include "gui.css.h"

#include <gtk/gtk.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RUN_INTERVAL_MS 300
#define LABEL_WIDTH 230
#define CELL 38
#define ROW_H 22
#define HEADER_H 24

static const char *STAGE_COLORS[STAGE_COUNT] = {"#2f67a8", "#6f55a5", "#c47f14", "#23866a", "#b33f5a"};
static const char *STAGE_CLASSES[STAGE_COUNT] = {"s-if", "s-id", "s-ex", "s-mem", "s-wb"};
static const char *INK = "#18212b";
static const char *MUTED = "#5d6a77";
static const char *LINE = "#d3d9e0";
static const char *BAD = "#b3261e";

typedef struct {
    CPU cpu;
    uint32_t words[DATA_START];
    int word_count;
    gboolean assembled;
    guint timer;
    char status[256];
    gboolean status_bad;

    GtkWidget *window;
    GtkWidget *examples, *open_button, *assemble_button, *reset_button, *run_button, *step_button, *cycle_label;
    GtkWidget *status_label;
    GtkTextBuffer *source;
    GtkWidget *error_label;
    GtkWidget *word_area, *word_title;
    GtkWidget *labels_area, *grid_area, *diagram_vscroll, *diagram_hscroll;
    GtkWidget *stage_ins[STAGE_COUNT], *stage_detail[STAGE_COUNT];
    GtkWidget *reg_boxes[REGISTER_COUNT], *reg_values[REGISTER_COUNT];
    GtkWidget *memory_box;
    GtkTextBuffer *log;
    GtkWidget *log_view;
    GtkWidget *stats_label;
} App;

static void refresh(App *app);

/* ------------------------------------------------------------------ helpers */

static void set_rgb(cairo_t *cr, const char *hex, double alpha) {
    GdkRGBA c;
    gdk_rgba_parse(&c, hex);
    cairo_set_source_rgba(cr, c.red, c.green, c.blue, alpha);
}

static void text_size(cairo_t *cr, const char *font, const char *text, int *w, int *h) {
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *desc = pango_font_description_from_string(font);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_text(layout, text, -1);
    pango_layout_get_pixel_size(layout, w, h);
    g_object_unref(layout);
}

static void draw_text(cairo_t *cr, const char *font, const char *text, double x, double y, double max_width, gboolean strike) {
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *desc = pango_font_description_from_string(font);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_text(layout, text, -1);
    if (strike) {
        PangoAttrList *attrs = pango_attr_list_new();
        pango_attr_list_insert(attrs, pango_attr_strikethrough_new(TRUE));
        pango_layout_set_attributes(layout, attrs);
        pango_attr_list_unref(attrs);
    }
    if (max_width > 0) {
        pango_layout_set_width(layout, (int) (max_width * PANGO_SCALE));
        pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    }
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

static void draw_centered(cairo_t *cr, const char *font, const char *text, double cx, double cy) {
    int w, h;
    text_size(cr, font, text, &w, &h);
    draw_text(cr, font, text, cx - w / 2.0, cy - h / 2.0, 0, FALSE);
}

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

static void add_class(GtkWidget *w, const char *name) {
    gtk_style_context_add_class(gtk_widget_get_style_context(w), name);
}

static void set_class(GtkWidget *w, const char *name, gboolean on) {
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    if (on) gtk_style_context_add_class(sc, name);
    else gtk_style_context_remove_class(sc, name);
}

static GtkWidget *label(const char *text, const char *klass) {
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (klass) add_class(l, klass);
    return l;
}

static void clear_container(GtkWidget *container) {
    GList *children = gtk_container_get_children(GTK_CONTAINER(container));
    for (GList *c = children; c; c = c->next) gtk_widget_destroy(GTK_WIDGET(c->data));
    g_list_free(children);
}

static void append_log(App *app, const char *tag, const char *text) {
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(app->log, &end);
    if (tag) gtk_text_buffer_insert_with_tags_by_name(app->log, &end, text, -1, tag, NULL);
    else gtk_text_buffer_insert(app->log, &end, text, -1);
}

static void scroll_log(App *app) {
    GtkTextMark *mark = gtk_text_buffer_get_mark(app->log, "end");
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(app->log, &end);
    gtk_text_buffer_move_mark(app->log, mark, &end);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(app->log_view), mark);
}

/* ------------------------------------------------------------------ simulation control */

static void on_event(void *ctx, int cycle, const char *message) {
    App *app = ctx;
    char stamp[24];
    snprintf(stamp, sizeof stamp, "%4d  ", cycle);
    append_log(app, "cycle", stamp);
    gboolean bad = g_str_has_prefix(message, "Stopped") || g_str_has_prefix(message, "Flushed");
    append_log(app, bad ? "bad" : NULL, message);
    append_log(app, NULL, "\n");
}

static void stop_timer(App *app) {
    if (app->timer) {
        g_source_remove(app->timer);
        app->timer = 0;
    }
}

static void reset(App *app) {
    stop_timer(app);
    Callbacks cb = {on_event, app};
    cpu_init(&app->cpu, cb);
    if (app->assembled) cpu_load(&app->cpu, app->words, app->word_count);
    gtk_text_buffer_set_text(app->log, "", -1);
    app->status_bad = FALSE;
    if (app->assembled) snprintf(app->status, sizeof app->status, "%d instructions loaded at address 0. Step one cycle at a time, or run.", app->word_count);
    refresh(app);
}

static gboolean assemble(App *app) {
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(app->source, &start, &end);
    char *text = gtk_text_buffer_get_text(app->source, &start, &end, FALSE);
    char error[256];
    int n = cpu_assemble(text, app->words, DATA_START, error, sizeof error);
    g_free(text);
    if (n < 0) {
        app->assembled = FALSE;
        gtk_label_set_text(GTK_LABEL(app->error_label), error);
        snprintf(app->status, sizeof app->status, "The program didn't assemble. Fix the line below the editor and assemble again.");
        app->status_bad = TRUE;
        stop_timer(app);
        Callbacks cb = {on_event, app};
        cpu_init(&app->cpu, cb);
        refresh(app);
        return FALSE;
    }
    app->word_count = n;
    app->assembled = TRUE;
    gtk_label_set_text(GTK_LABEL(app->error_label), "");
    reset(app);
    return TRUE;
}

static void step(App *app) {
    if (!app->assembled) return;
    cpu_step(&app->cpu);
    CPU *cpu = &app->cpu;
    if (cpu->stopped) {
        snprintf(app->status, sizeof app->status, "Stopped: %s", cpu->stop_reason);
        app->status_bad = TRUE;
    } else if (cpu_finished(cpu)) {
        snprintf(app->status, sizeof app->status, "Finished: %d instructions in %d cycles.", cpu->retired, cpu->cycle);
    } else {
        int busy = 0, part;
        for (int st = 0; st < STAGE_COUNT; st++) busy += cpu_row_in(cpu, (Stage) st, &part) != NULL;
        snprintf(app->status, sizeof app->status, "%d completed, %d in the pipeline, %d flushed so far.",
                 cpu->retired, busy, cpu->flushes);
    }
    if (cpu_finished(cpu)) stop_timer(app);
    refresh(app);
}

static gboolean on_timer(gpointer data) {
    App *app = data;
    step(app);
    return app->timer ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void on_step(GtkButton *b, App *app) { (void) b; step(app); }
static void on_reset(GtkButton *b, App *app) { (void) b; reset(app); }
static void on_assemble(GtkButton *b, App *app) { (void) b; assemble(app); }

static void on_run(GtkButton *b, App *app) {
    (void) b;
    if (app->timer) stop_timer(app);
    else app->timer = g_timeout_add(RUN_INTERVAL_MS, on_timer, app);
    refresh(app);
}

static gboolean load_file(App *app, const char *path) {
    char *text = NULL;
    if (!g_file_get_contents(path, &text, NULL, NULL)) {
        snprintf(app->status, sizeof app->status, "Can't open %s.", path);
        app->status_bad = TRUE;
        refresh(app);
        return FALSE;
    }
    gtk_text_buffer_set_text(app->source, text, -1);
    g_free(text);
    return assemble(app);
}

static char *examples_dir(void) {
    const char *candidates[] = {"programs", "../programs", NULL};
    for (int i = 0; candidates[i]; i++) {
        if (g_file_test(candidates[i], G_FILE_TEST_IS_DIR)) return g_strdup(candidates[i]);
    }
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (exe) {
        char *dir = g_path_get_dirname(exe);
        char *path = g_build_filename(dir, "..", "programs", NULL);
        g_free(dir);
        g_free(exe);
        if (g_file_test(path, G_FILE_TEST_IS_DIR)) return path;
        g_free(path);
    }
    return NULL;
}

static void on_example(GtkComboBox *combo, App *app) {
    const char *id = gtk_combo_box_get_active_id(combo);
    if (id && *id) load_file(app, id);
}

static void on_open(GtkButton *b, App *app) {
    (void) b;
    GtkWidget *chooser = gtk_file_chooser_dialog_new("Open a program", GTK_WINDOW(app->window), GTK_FILE_CHOOSER_ACTION_OPEN,
        "Cancel", GTK_RESPONSE_CANCEL, "Open", GTK_RESPONSE_ACCEPT, NULL);
    char *dir = examples_dir();
    if (dir) {
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(chooser), dir);
        g_free(dir);
    }
    if (gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        load_file(app, path);
        g_free(path);
    }
    gtk_widget_destroy(chooser);
}

/* ------------------------------------------------------------------ pipeline diagram */

static int visible_cycles(const App *app) {
    int c = app->cpu.cycle + 2;
    return c < 20 ? 20 : c;
}

static void size_diagram(App *app) {
    int rows = app->cpu.row_count > 0 ? app->cpu.row_count : 1;
    int h = HEADER_H + rows * ROW_H + 6;
    gtk_widget_set_size_request(app->labels_area, LABEL_WIDTH, h);
    gtk_widget_set_size_request(app->grid_area, visible_cycles(app) * CELL + 8, h);
}

static gboolean draw_labels(GtkWidget *widget, cairo_t *cr, App *app) {
    (void) widget;
    const CPU *cpu = &app->cpu;
    set_rgb(cr, MUTED, 1);
    draw_text(cr, "Inter 8.5", "Address  Instruction", 6, 5, 0, FALSE);
    if (cpu->row_count == 0) {
        draw_text(cr, "Inter 9.5", "Nothing fetched yet.", 6, HEADER_H + 3, 0, FALSE);
    }
    for (int i = 0; i < cpu->row_count; i++) {
        const Row *r = &cpu->rows[i];
        double y = HEADER_H + i * ROW_H;
        gboolean gone = r->flushed >= 0;
        char addr[16];
        snprintf(addr, sizeof addr, "%d", r->pc);
        set_rgb(cr, gone ? "#a2adb8" : MUTED, 1);
        int w, h;
        text_size(cr, "Inter 9", addr, &w, &h);
        draw_text(cr, "Inter 9", addr, 34 - w, y + 3, 0, FALSE);
        set_rgb(cr, gone ? "#a2adb8" : INK, 1);
        draw_text(cr, "JetBrains Mono 9", r->text, 52, y + 3, LABEL_WIDTH - 58, gone);
    }
    return FALSE;
}

static gboolean draw_grid(GtkWidget *widget, cairo_t *cr, App *app) {
    (void) widget;
    const CPU *cpu = &app->cpu;
    int cycles = visible_cycles(app);
    int rows = cpu->row_count;
    double height = HEADER_H + (rows > 0 ? rows : 1) * ROW_H;

    /* the current cycle's column */
    if (cpu->cycle > 0) {
        set_rgb(cr, "#dfe5ec", 1);
        cairo_rectangle(cr, (cpu->cycle - 1) * CELL, 0, CELL, height + 4);
        cairo_fill(cr);
    }
    for (int c = 1; c <= cycles; c++) {
        double x = (c - 1) * CELL;
        char num[16];
        snprintf(num, sizeof num, "%d", c);
        set_rgb(cr, c == cpu->cycle ? INK : MUTED, 1);
        draw_centered(cr, c == cpu->cycle ? "Inter Bold 8.5" : "Inter 8.5", num, x + CELL / 2.0, 12);
        set_rgb(cr, LINE, 0.7);
        cairo_rectangle(cr, x, HEADER_H - 2, 1, height - HEADER_H + 2);
        cairo_fill(cr);
    }
    for (int i = 0; i < rows; i++) {
        const Row *r = &cpu->rows[i];
        double y = HEADER_H + i * ROW_H;
        for (int c = r->fetched; c <= cpu->cycle && c <= r->fetched + 6; c++) {
            int part;
            int s = cpu_stage_of(r, c, &part);
            if (s < 0) break;
            double x = (c - 1) * CELL + 2;
            gboolean killed = r->flushed == c;
            set_rgb(cr, killed ? "#c4ccd4" : STAGE_COLORS[s], 1);
            rounded_rect(cr, x, y + 2, CELL - 4, ROW_H - 4, 3);
            cairo_fill(cr);
            char name[8];
            if (part) snprintf(name, sizeof name, "%s%d", cpu_stage_name((Stage) s), part);
            else snprintf(name, sizeof name, "%s", cpu_stage_name((Stage) s));
            set_rgb(cr, killed ? INK : "#ffffff", 1);
            draw_centered(cr, "Inter Semi-Bold 8", name, x + (CELL - 4) / 2.0, y + ROW_H / 2.0);
            if (killed) {
                set_rgb(cr, BAD, 1);
                cairo_set_line_width(cr, 1.6);
                cairo_move_to(cr, x + 3, y + 5);
                cairo_line_to(cr, x + CELL - 7, y + ROW_H - 5);
                cairo_stroke(cr);
            }
        }
    }
    return FALSE;
}

static gboolean scroll_diagram(gpointer data) {
    App *app = data;
    GtkAdjustment *h = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(app->diagram_hscroll));
    double target = app->cpu.cycle * CELL - gtk_adjustment_get_page_size(h) + 3 * CELL;
    target = target > 0 ? ceil(target / CELL) * CELL : 0; /* start on a whole cycle */
    double max = gtk_adjustment_get_upper(h) - gtk_adjustment_get_page_size(h);
    if (target > max) target = max > 0 ? floor(max / CELL) * CELL : 0;
    gtk_adjustment_set_value(h, target);
    GtkAdjustment *v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(app->diagram_vscroll));
    double bottom = HEADER_H + app->cpu.row_count * ROW_H + 8 - gtk_adjustment_get_page_size(v);
    gtk_adjustment_set_value(v, bottom > 0 ? bottom : 0);
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ instruction word */

typedef struct {
    const char *name;
    int bits;
    long value;
} Field;

static int fields_of(Fields f, Field *out) {
    int n = 0;
    out[n++] = (Field) {"op", 4, f.op};
    switch (cpu_format(f.op)) {
        case FORMAT_R:
            out[n++] = (Field) {"R1", 5, f.r1};
            out[n++] = (Field) {"R2", 5, f.r2};
            out[n++] = (Field) {"R3", 5, f.r3};
            out[n++] = (Field) {"shift amount", 13, f.shamt};
            break;
        case FORMAT_I:
            out[n++] = (Field) {"R1", 5, f.r1};
            out[n++] = (Field) {"R2", 5, f.r2};
            out[n++] = (Field) {"immediate", 18, f.imm};
            break;
        case FORMAT_J:
            out[n++] = (Field) {"address", 28, (long) f.address};
            break;
    }
    return n;
}

/* The instruction being decoded, or else the last one fetched. */
static const Row *word_row(const App *app, const char **where) {
    int part;
    const Row *r = cpu_row_in(&app->cpu, STAGE_ID, &part);
    if (r) { *where = "being decoded"; return r; }
    r = cpu_row_in(&app->cpu, STAGE_IF, &part);
    if (r) { *where = "just fetched"; return r; }
    *where = "";
    return NULL;
}

static gboolean draw_word(GtkWidget *widget, cairo_t *cr, App *app) {
    double width = gtk_widget_get_allocated_width(widget);
    const char *where;
    const Row *r = word_row(app, &where);
    if (!r) {
        set_rgb(cr, MUTED, 1);
        draw_text(cr, "Inter 9.5", "The instruction in decode shows here, bit by bit.", 0, 4, 0, FALSE);
        return FALSE;
    }
    Fields f = cpu_decode(r->word);
    Field fields[6];
    int n = fields_of(f, fields);
    const char *colors[] = {"#18212b", "#2f67a8", "#6f55a5", "#23866a", "#c47f14", "#b33f5a"};
    double bit = width / 32.0;
    int position = 31;
    double x = 0;
    for (int i = 0; i < n; i++) {
        double w = fields[i].bits * bit;
        set_rgb(cr, colors[i], 0.12);
        cairo_rectangle(cr, x, 0, w - 2, 26);
        cairo_fill(cr);
        set_rgb(cr, colors[i], 1);
        cairo_rectangle(cr, x, 24, w - 2, 2);
        cairo_fill(cr);
        for (int b = 0; b < fields[i].bits; b++, position--) {
            char digit[2] = {(char) ('0' + ((r->word >> position) & 1)), 0};
            set_rgb(cr, INK, 1);
            draw_centered(cr, "JetBrains Mono 8.5", digit, x + b * bit + bit / 2 - 1, 12);
        }
        char caption[48];
        snprintf(caption, sizeof caption, "%s %ld", fields[i].name, fields[i].value);
        set_rgb(cr, colors[i], 1);
        draw_text(cr, "Inter Semi-Bold 8.5", caption, x, 32, w - 4, FALSE);
        x += w;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ refresh */

static void stage_text(const CPU *cpu, Stage s, const Row *r, int part, char *buf, size_t n) {
    const Fields *f = &r->f;
    switch (s) {
        case STAGE_IF:
            snprintf(buf, n, "Read from address %d", r->pc);
            break;
        case STAGE_ID:
            if (part == 1) snprintf(buf, n, "Split the word into fields");
            else if (f->op == OP_J) snprintf(buf, n, "No registers to read");
            else if (f->op == OP_ADD || f->op == OP_SUB) snprintf(buf, n, "Read R%d = %d, R%d = %d", f->r2, r->b, f->r3, r->c);
            else if (f->op == OP_BNE || f->op == OP_SW) snprintf(buf, n, "Read R%d = %d, R%d = %d", f->r1, r->a, f->r2, r->b);
            else snprintf(buf, n, "Read R%d = %d", f->r2, r->b);
            break;
        case STAGE_EX:
            if (f->op == OP_BNE) {
                if (part == 1) snprintf(buf, n, "Compare %d and %d", r->a, r->b);
                else snprintf(buf, n, r->a != r->b ? "Taken: PC = %d" : "Not taken", r->result);
            } else if (f->op == OP_J) {
                snprintf(buf, n, part == 1 ? "Target %d" : "PC = %d", r->result);
            } else if (f->op == OP_LW || f->op == OP_SW) {
                snprintf(buf, n, "Address %d", r->result);
            } else {
                snprintf(buf, n, part == 1 ? "ALU result %d" : "Result %d ready", r->result);
            }
            break;
        case STAGE_MEM:
            if (f->op == OP_LW) snprintf(buf, n, "MEM[%d] is %d", r->result, r->loaded);
            else if (f->op == OP_SW) snprintf(buf, n, "MEM[%d] = %d", r->result, r->a);
            else snprintf(buf, n, "No memory access");
            break;
        case STAGE_WB:
            if (f->op == OP_BNE || f->op == OP_J || f->op == OP_SW) snprintf(buf, n, "Nothing to write");
            else if (f->r1 == 0) snprintf(buf, n, "R0 stays 0");
            else snprintf(buf, n, "R%d = %d", f->r1, cpu->reg[f->r1]);
            break;
        default:
            buf[0] = '\0';
    }
}

static void refresh(App *app) {
    CPU *cpu = &app->cpu;
    char text[160];
    snprintf(text, sizeof text, "Cycle %d", cpu->cycle);
    gtk_label_set_text(GTK_LABEL(app->cycle_label), text);
    gtk_label_set_text(GTK_LABEL(app->status_label), app->status);
    set_class(app->status_label, "bad", app->status_bad);

    gboolean done = !app->assembled || cpu_finished(cpu);
    gtk_widget_set_sensitive(app->step_button, !done && !app->timer);
    gtk_widget_set_sensitive(app->run_button, !done);
    gtk_button_set_label(GTK_BUTTON(app->run_button), app->timer ? "Pause" : "Run");

    for (int s = 0; s < STAGE_COUNT; s++) {
        int part;
        const Row *r = cpu->cycle > 0 ? cpu_row_in(cpu, (Stage) s, &part) : NULL;
        if (!r) {
            gtk_label_set_text(GTK_LABEL(app->stage_ins[s]), "");
            gtk_label_set_text(GTK_LABEL(app->stage_detail[s]), "Idle");
            set_class(app->stage_detail[s], "stage-idle", TRUE);
            set_class(app->stage_detail[s], "flushed", FALSE);
            continue;
        }
        gtk_label_set_text(GTK_LABEL(app->stage_ins[s]), r->text);
        if (r->flushed == cpu->cycle) {
            snprintf(text, sizeof text, "Flushed: a branch ahead of it was taken");
        } else {
            char detail[120];
            stage_text(cpu, (Stage) s, r, part, detail, sizeof detail);
            if (part) snprintf(text, sizeof text, "%s, cycle %d of 2", detail, part);
            else snprintf(text, sizeof text, "%s", detail);
        }
        gtk_label_set_text(GTK_LABEL(app->stage_detail[s]), text);
        set_class(app->stage_detail[s], "stage-idle", FALSE);
        set_class(app->stage_detail[s], "flushed", r->flushed == cpu->cycle);
    }

    for (int i = 0; i < REGISTER_COUNT; i++) {
        snprintf(text, sizeof text, "%d", cpu->reg[i]);
        gtk_label_set_text(GTK_LABEL(app->reg_values[i]), text);
        set_class(app->reg_boxes[i], "changed", cpu->last_reg_write == i);
        set_class(app->reg_boxes[i], "zero", cpu->reg[i] == 0 && cpu->last_reg_write != i);
    }

    clear_container(app->memory_box);
    int shown = 0;
    for (int a = DATA_START; a < MEMORY_WORDS; a++) {
        if (!cpu->memory[a] && cpu->last_mem_write != a) continue;
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        add_class(row, "mem-row");
        if (cpu->last_mem_write == a) add_class(row, "changed");
        snprintf(text, sizeof text, "MEM[%d]", a);
        GtkWidget *k = label(text, "mono");
        gtk_widget_set_size_request(k, 92, -1);
        gtk_box_pack_start(GTK_BOX(row), k, FALSE, FALSE, 0);
        snprintf(text, sizeof text, "%d", cpu->memory[a]);
        gtk_box_pack_start(GTK_BOX(row), label(text, "mono"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(app->memory_box), row, FALSE, FALSE, 0);
        shown++;
    }
    if (!shown) gtk_box_pack_start(GTK_BOX(app->memory_box), label("Every data word is 0. SW writes show up here.", "empty"), FALSE, FALSE, 0);
    gtk_widget_show_all(app->memory_box);

    if (cpu->retired > 0) {
        snprintf(text, sizeof text, "%d done, %.2f cycles each, %d flushed, %d forwarded",
                 cpu->retired, (double) cpu->cycle / cpu->retired, cpu->flushes, cpu->forwards);
    } else {
        snprintf(text, sizeof text, "%d instructions in memory", app->assembled ? app->word_count : 0);
    }
    gtk_label_set_text(GTK_LABEL(app->stats_label), text);

    const char *where;
    const Row *r = word_row(app, &where);
    if (r) snprintf(text, sizeof text, "%s, %s", r->text, where);
    else snprintf(text, sizeof text, "No instruction in decode");
    gtk_label_set_text(GTK_LABEL(app->word_title), text);

    size_diagram(app);
    gtk_widget_queue_draw(app->labels_area);
    gtk_widget_queue_draw(app->grid_area);
    gtk_widget_queue_draw(app->word_area);
    scroll_log(app);
    g_idle_add(scroll_diagram, app);
}

/* ------------------------------------------------------------------ layout */

static GtkWidget *panel(const char *title, GtkWidget *note, GtkWidget *content) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    add_class(box, "panel");
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(head), label(title, "panel-title"), FALSE, FALSE, 0);
    if (note) {
        gtk_widget_set_valign(note, GTK_ALIGN_END);
        gtk_box_pack_start(GTK_BOX(head), note, TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), head, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), content, TRUE, TRUE, 0);
    return box;
}

static GtkWidget *scrolled(GtkWidget *child, GtkPolicyType h, GtkPolicyType v) {
    GtkWidget *s = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), h, v);
    gtk_container_add(GTK_CONTAINER(s), child);
    return s;
}

static void build(App *app) {
    app->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app->window), "Pipeline CPU Simulator");
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1440, 940);
    g_signal_connect(app->window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    add_class(root, "root");
    gtk_container_add(GTK_CONTAINER(app->window), root);

    /* toolbar */
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    add_class(bar, "toolbar");
    gtk_box_pack_start(GTK_BOX(bar), label("Pipeline CPU", "app-title"), FALSE, FALSE, 0);
    GtkWidget *gap = gtk_label_new("");
    gtk_widget_set_size_request(gap, 16, -1);
    gtk_box_pack_start(GTK_BOX(bar), gap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), label("Example", NULL), FALSE, FALSE, 0);
    app->examples = gtk_combo_box_text_new();
    gtk_box_pack_start(GTK_BOX(bar), app->examples, FALSE, FALSE, 0);
    app->open_button = gtk_button_new_with_label("Open file...");
    gtk_box_pack_start(GTK_BOX(bar), app->open_button, FALSE, FALSE, 0);

    app->step_button = gtk_button_new_with_label("Step");
    add_class(app->step_button, "primary");
    app->run_button = gtk_button_new_with_label("Run");
    app->reset_button = gtk_button_new_with_label("Reset");
    gtk_widget_set_size_request(app->step_button, 72, -1);
    gtk_widget_set_size_request(app->run_button, 72, -1);
    gtk_box_pack_end(GTK_BOX(bar), app->step_button, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), app->run_button, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), app->reset_button, FALSE, FALSE, 0);
    app->cycle_label = label("Cycle 0", "cycle");
    gtk_box_pack_end(GTK_BOX(bar), app->cycle_label, FALSE, FALSE, 18);
    gtk_box_pack_start(GTK_BOX(root), bar, FALSE, FALSE, 0);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(body), 14);
    gtk_box_pack_start(GTK_BOX(root), body, TRUE, TRUE, 0);

    /* left: program and its machine code */
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_size_request(left, 400, -1);
    gtk_box_pack_start(GTK_BOX(body), left, FALSE, FALSE, 0);

    GtkWidget *editor = gtk_text_view_new();
    add_class(editor, "editor");
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(editor), 8);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(editor), 6);
    app->source = gtk_text_view_get_buffer(GTK_TEXT_VIEW(editor));
    GtkWidget *editor_scroll = scrolled(editor, GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    add_class(editor_scroll, "editor-frame");
    gtk_widget_set_vexpand(editor_scroll, TRUE);
    GtkWidget *program_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_pack_start(GTK_BOX(program_box), editor_scroll, TRUE, TRUE, 0);
    app->error_label = label("", "error");
    gtk_label_set_line_wrap(GTK_LABEL(app->error_label), TRUE);
    gtk_box_pack_start(GTK_BOX(program_box), app->error_label, FALSE, FALSE, 0);
    app->assemble_button = gtk_button_new_with_label("Assemble and load");
    gtk_widget_set_halign(app->assemble_button, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(program_box), app->assemble_button, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left), panel("Program", label("Edit, then assemble. Labels work with BNE and J.", "panel-note"), program_box), TRUE, TRUE, 0);

    app->word_area = gtk_drawing_area_new();
    gtk_widget_set_size_request(app->word_area, -1, 52);
    g_signal_connect(app->word_area, "draw", G_CALLBACK(draw_word), app);
    app->word_title = label("", "panel-note");
    gtk_label_set_ellipsize(GTK_LABEL(app->word_title), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(left), panel("Instruction word", app->word_title, app->word_area), FALSE, FALSE, 0);

    /* right: diagram, stages, state */
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(body), right, TRUE, TRUE, 0);

    app->status_label = label("", "status");
    gtk_box_pack_start(GTK_BOX(right), app->status_label, FALSE, FALSE, 0);

    app->labels_area = gtk_drawing_area_new();
    g_signal_connect(app->labels_area, "draw", G_CALLBACK(draw_labels), app);
    app->grid_area = gtk_drawing_area_new();
    g_signal_connect(app->grid_area, "draw", G_CALLBACK(draw_grid), app);
    app->diagram_hscroll = scrolled(app->grid_area, GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    GtkWidget *diagram_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(diagram_row), app->labels_area, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(diagram_row), app->diagram_hscroll, TRUE, TRUE, 0);
    app->diagram_vscroll = scrolled(diagram_row, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(app->diagram_vscroll, -1, 300);
    GtkWidget *diagram_note = label("Fetch only happens on odd cycles: memory is shared with MEM, which falls on even ones.", "panel-note");
    gtk_box_pack_start(GTK_BOX(right), panel("Pipeline", diagram_note, app->diagram_vscroll), TRUE, TRUE, 0);

    GtkWidget *stages = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_set_homogeneous(GTK_BOX(stages), TRUE);
    const char *stage_titles[STAGE_COUNT] = {"IF  fetch", "ID  decode", "EX  execute", "MEM  memory", "WB  write back"};
    for (int s = 0; s < STAGE_COUNT; s++) {
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
        add_class(card, "stage-card");
        GtkWidget *name = label(cpu_stage_name((Stage) s), "stage-name");
        add_class(name, STAGE_CLASSES[s]);
        GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(head), name, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(head), label(strchr(stage_titles[s], ' ') + 2, "muted"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), head, FALSE, FALSE, 0);
        app->stage_ins[s] = label("", "stage-ins");
        gtk_label_set_ellipsize(GTK_LABEL(app->stage_ins[s]), PANGO_ELLIPSIZE_END);
        app->stage_detail[s] = label("Idle", "stage-detail");
        gtk_label_set_line_wrap(GTK_LABEL(app->stage_detail[s]), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(app->stage_detail[s]), 18);
        gtk_label_set_lines(GTK_LABEL(app->stage_detail[s]), 2);
        gtk_label_set_ellipsize(GTK_LABEL(app->stage_detail[s]), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(card), app->stage_ins[s], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(card), app->stage_detail[s], FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(stages), card, TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(right), stages, FALSE, FALSE, 0);

    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(right), bottom, FALSE, FALSE, 0);

    GtkWidget *regs = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(regs), 4);
    gtk_grid_set_column_spacing(GTK_GRID(regs), 4);
    gtk_grid_set_column_homogeneous(GTK_GRID(regs), TRUE);
    for (int i = 0; i < REGISTER_COUNT; i++) {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        add_class(box, "reg");
        char name[8];
        snprintf(name, sizeof name, "R%d", i);
        GtkWidget *n = label(name, "reg-name");
        gtk_widget_set_size_request(n, 24, -1);
        gtk_box_pack_start(GTK_BOX(box), n, FALSE, FALSE, 0);
        app->reg_values[i] = label("0", "reg-value");
        gtk_box_pack_start(GTK_BOX(box), app->reg_values[i], TRUE, TRUE, 0);
        app->reg_boxes[i] = box;
        gtk_grid_attach(GTK_GRID(regs), box, i / 8, i % 8, 1, 1);
    }
    GtkWidget *reg_panel = panel("Registers", label("R0 is always 0", "panel-note"), regs);
    gtk_widget_set_size_request(reg_panel, 420, -1);
    gtk_box_pack_start(GTK_BOX(bottom), reg_panel, FALSE, FALSE, 0);

    app->memory_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *mem_scroll = scrolled(app->memory_box, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(mem_scroll, -1, 236);
    GtkWidget *mem_panel = panel("Data memory", label("1024 to 2047", "panel-note"), mem_scroll);
    gtk_widget_set_size_request(mem_panel, 230, -1);
    gtk_box_pack_start(GTK_BOX(bottom), mem_panel, FALSE, FALSE, 0);

    app->log_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(app->log_view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(app->log_view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(app->log_view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(app->log_view), 34);
    gtk_text_view_set_indent(GTK_TEXT_VIEW(app->log_view), -30);
    add_class(app->log_view, "log");
    app->log = gtk_text_view_get_buffer(GTK_TEXT_VIEW(app->log_view));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(app->log, &end);
    gtk_text_buffer_create_mark(app->log, "end", &end, FALSE);
    gtk_text_buffer_create_tag(app->log, "cycle", "foreground", MUTED, NULL);
    gtk_text_buffer_create_tag(app->log, "bad", "foreground", BAD, NULL);
    GtkWidget *log_scroll = scrolled(app->log_view, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(log_scroll, -1, 236);
    app->stats_label = label("", "panel-note");
    gtk_box_pack_start(GTK_BOX(bottom), panel("Log", app->stats_label, log_scroll), TRUE, TRUE, 0);

    g_signal_connect(app->step_button, "clicked", G_CALLBACK(on_step), app);
    g_signal_connect(app->run_button, "clicked", G_CALLBACK(on_run), app);
    g_signal_connect(app->reset_button, "clicked", G_CALLBACK(on_reset), app);
    g_signal_connect(app->assemble_button, "clicked", G_CALLBACK(on_assemble), app);
    g_signal_connect(app->open_button, "clicked", G_CALLBACK(on_open), app);
}

static void fill_examples(App *app, const char *selected) {
    char *dir = examples_dir();
    if (!dir) return;
    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d) { g_free(dir); return; }
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    const char *name;
    while ((name = g_dir_read_name(d))) {
        if (g_str_has_suffix(name, ".asm")) g_ptr_array_add(names, g_strdup(name));
    }
    g_dir_close(d);
    g_ptr_array_sort(names, (GCompareFunc) g_strcmp0);
    for (guint i = 0; i < names->len; i++) {
        const char *file = g_ptr_array_index(names, i);
        char *path = g_build_filename(dir, file, NULL);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app->examples), path, file);
        if (selected && g_str_has_suffix(selected, file)) gtk_combo_box_set_active_id(GTK_COMBO_BOX(app->examples), path);
        g_free(path);
    }
    g_ptr_array_free(names, TRUE);
    g_free(dir);
}

/* ------------------------------------------------------------------ main */

typedef struct {
    App *app;
    const char *path;
} Shot;

static gboolean take_screenshot(gpointer data) {
    Shot *shot = data;
    GtkWidget *w = shot->app->window;
    int width = gtk_widget_get_allocated_width(w), height = gtk_widget_get_allocated_height(w);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    cairo_t *cr = cairo_create(surface);
    gtk_widget_draw(w, cr);
    cairo_destroy(cr);
    if (cairo_surface_write_to_png(surface, shot->path) != CAIRO_STATUS_SUCCESS) g_printerr("Couldn't write %s\n", shot->path);
    cairo_surface_destroy(surface);
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    static App app;
    const char *program = NULL, *screenshot = NULL;
    int run = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--run") == 0 && i + 1 < argc) run = atoi(argv[++i]);
        else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) screenshot = argv[++i];
        else if (argv[i][0] != '-') program = argv[i];
    }

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, APP_CSS, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    build(&app);
    Callbacks cb = {on_event, &app};
    cpu_init(&app.cpu, cb);

    char *default_program = NULL;
    if (!program) {
        char *dir = examples_dir();
        if (dir) {
            default_program = g_build_filename(dir, "loop.asm", NULL);
            if (g_file_test(default_program, G_FILE_TEST_EXISTS)) program = default_program;
            g_free(dir);
        }
    }
    fill_examples(&app, program);
    g_signal_connect(app.examples, "changed", G_CALLBACK(on_example), &app);
    if (program) load_file(&app, program);
    else {
        snprintf(app.status, sizeof app.status, "Write a program on the left and assemble it.");
        refresh(&app);
    }
    for (int i = 0; i < run && !cpu_finished(&app.cpu); i++) step(&app);

    gtk_widget_show_all(app.window);
    if (screenshot) {
        static Shot shot;
        shot.app = &app;
        shot.path = screenshot;
        g_timeout_add(800, take_screenshot, &shot);
    }
    gtk_main();
    g_free(default_program);
    return 0;
}
