#include "ListBox.h"
#include "../common/Globals.h"
#include "../common/Logging.h"
#include "../common/ResourcePaths.h"
#include "../managers/InputManager.h"
#include "../managers/PadNav.h"
#include "Label.h"
#include <stdlib.h>
#include <string.h>

#define LIST_BOX_TEXT_PADDING_X  6
#define LIST_BOX_SCROLLBAR_WIDTH 10
#define LIST_BOX_SCROLLBAR_HIT   14 // a little wider than drawn, easier to grab
#define LIST_BOX_MIN_THUMB       16

struct ListBox {
    const char *font_path;
    char      **items;  // copies of the item texts
    Label     **labels; // one label per visible row, re-used while scrolling
    int         item_count;
    int         x;
    int         y;
    int         width;
    int         visible_rows;
    int         max_rows; // labels allocated at creation
    int         row_height;
    int         scroll_offset;
    int         selected_index;
    int         hovered_index;
    bool        armed;
    bool        prev_mouse_left;
    bool        dragging_thumb;
    int         drag_offset; // mouse y minus thumb top while dragging
    SDL_Color   background;
};

static void ListBox__ClearItems(ListBox *list_box) {
    for (int i = 0; i < list_box->item_count; i++) {
        free(list_box->items[i]);
    }

    free(list_box->items);
    list_box->items      = NULL;
    list_box->item_count = 0;
}

static void ListBox__ClampScroll(ListBox *list_box) {
    const int max_offset =
        list_box->item_count > list_box->visible_rows ? list_box->item_count - list_box->visible_rows : 0;

    if (list_box->scroll_offset > max_offset) {
        list_box->scroll_offset = max_offset;
    }

    if (list_box->scroll_offset < 0) {
        list_box->scroll_offset = 0;
    }
}

static void ListBox__EnsureVisible(ListBox *list_box, const int index) {
    if (index < list_box->scroll_offset) {
        list_box->scroll_offset = index;
    } else if (index >= list_box->scroll_offset + list_box->visible_rows) {
        list_box->scroll_offset = index - list_box->visible_rows + 1;
    }

    ListBox__ClampScroll(list_box);
}

ListBox *ListBox_Create(const char *font_path, const int x, const int y, const int width, const int visible_rows,
                        const int row_height) {
    ListBox *list_box = malloc(sizeof(ListBox));
    FAIL_IF_NULL(list_box);
    memset(list_box, 0, sizeof(ListBox));

    list_box->font_path      = font_path;
    list_box->x              = x;
    list_box->y              = y;
    list_box->width          = width;
    list_box->visible_rows   = visible_rows;
    list_box->max_rows       = visible_rows;
    list_box->row_height     = row_height;
    list_box->selected_index = -1;
    list_box->hovered_index  = -1;
    list_box->background     = (SDL_Color){0, 0, 0, 170};

    // Only the visible rows get a label (each label holds a font), so long lists stay cheap.
    list_box->labels = calloc(visible_rows, sizeof(Label *));
    FAIL_IF_NULL(list_box->labels);
    for (int i = 0; i < visible_rows; i++) {
        list_box->labels[i] = Label_Create(font_path, PALETTE_STATIC);
        Label_SetAlignment(list_box->labels[i], LABEL_ALIGN_BEGIN, LABEL_ALIGN_CENTER);
    }

    return list_box;
}

void ListBox_Destroy(ListBox **list_box) {
    if (list_box == NULL || *list_box == NULL) {
        return;
    }

    ListBox__ClearItems(*list_box);
    for (int i = 0; i < (*list_box)->max_rows; i++) {
        Label_Destroy(&(*list_box)->labels[i]);
    }
    free((*list_box)->labels);
    free(*list_box);
    *list_box = NULL;
}

void ListBox_SetItems(ListBox *list_box, const char *const *items, const int item_count) {
    ListBox__ClearItems(list_box);

    list_box->items = calloc(item_count > 0 ? item_count : 1, sizeof(char *));
    FAIL_IF_NULL(list_box->items);

    for (int i = 0; i < item_count; i++) {
        list_box->items[i] = strdup(items[i] != NULL ? items[i] : "");
        FAIL_IF_NULL(list_box->items[i]);
    }

    list_box->item_count     = item_count;
    list_box->scroll_offset  = 0;
    list_box->selected_index = item_count > 0 ? 0 : -1;
    list_box->hovered_index  = -1;
}

void ListBox_SetBackground(ListBox *list_box, const uint8_t r, const uint8_t g, const uint8_t b, const uint8_t a) {
    list_box->background = (SDL_Color){r, g, b, a};
}

void ListBox_SetPosition(ListBox *list_box, const int x, const int y) {
    list_box->x = x;
    list_box->y = y;
}

void ListBox_SetVisibleRows(ListBox *list_box, const int rows) {
    list_box->visible_rows = rows < 1 ? 1 : (rows > list_box->max_rows ? list_box->max_rows : rows);
    const int max_offset =
        list_box->item_count > list_box->visible_rows ? list_box->item_count - list_box->visible_rows : 0;
    if (list_box->scroll_offset > max_offset) {
        list_box->scroll_offset = max_offset;
    }
}

int ListBox_GetSelectedIndex(const ListBox *list_box) { return list_box->selected_index; }

void ListBox_SetSelectedIndex(ListBox *list_box, const int index) {
    if (index < 0 || index >= list_box->item_count) {
        return;
    }

    list_box->selected_index = index;
    ListBox__EnsureVisible(list_box, index);
}

static int ListBox__MaxOffset(const ListBox *list_box) {
    return list_box->item_count > list_box->visible_rows ? list_box->item_count - list_box->visible_rows : 0;
}

static void ListBox__ThumbGeometry(const ListBox *list_box, int *thumb_y, int *thumb_h) {
    const int height     = list_box->visible_rows * list_box->row_height;
    const int max_offset = ListBox__MaxOffset(list_box);
    int       h          = list_box->item_count > 0 ? (height * list_box->visible_rows) / list_box->item_count : height;
    if (h < LIST_BOX_MIN_THUMB) {
        h = LIST_BOX_MIN_THUMB;
    }
    if (h > height) {
        h = height;
    }
    *thumb_h = h;
    *thumb_y = list_box->y + (max_offset > 0 ? ((height - h) * list_box->scroll_offset) / max_offset : 0);
}

bool ListBox_IsScrollable(const ListBox *list_box) { return ListBox__MaxOffset(list_box) > 0; }

bool ListBox_IsAtEnd(const ListBox *list_box) { return list_box->scroll_offset >= ListBox__MaxOffset(list_box); }

void ListBox_ScrollToStart(ListBox *list_box) { list_box->scroll_offset = 0; }

void ListBox_ScrollToEnd(ListBox *list_box) { list_box->scroll_offset = ListBox__MaxOffset(list_box); }

bool ListBox_Update(ListBox *list_box) {
    int  mouse_x;
    int  mouse_y;
    bool mouse_left;

    InputManager_GetMousePosition(&mouse_x, &mouse_y);
    InputManager_GetMouseButtons(&mouse_left, NULL, NULL);

    const bool was_mouse_left = list_box->prev_mouse_left;
    list_box->prev_mouse_left = mouse_left;

    const int  height  = list_box->visible_rows * list_box->row_height;
    const bool hovered = mouse_x >= list_box->x && mouse_x < list_box->x + list_box->width && mouse_y >= list_box->y &&
                         mouse_y < list_box->y + height;

    if (list_box->item_count > 0) { // (a controller: a row at a time, scrolling at the ends)
        const int rows = list_box->item_count < list_box->visible_rows ? list_box->item_count : list_box->visible_rows;
        PadNav_RegisterList(&(SDL_Rect){list_box->x, list_box->y, list_box->width, rows * list_box->row_height},
                            list_box->row_height, list_box->scroll_offset > 0,
                            list_box->scroll_offset + list_box->visible_rows < list_box->item_count);
    }
    // Always consume the wheel so scrolling elsewhere doesn't pile up and jump the list later.
    const int wheel = InputManager_ConsumeMouseWheel();
    const int rows  = hovered ? InputManager_ConsumePadRows() : 0; // (a controller: a row at a time)
    if (hovered && (wheel != 0 || rows != 0)) {
        list_box->scroll_offset -= (wheel * 3) + rows;
        ListBox__ClampScroll(list_box);
    }

    // Scrollbar: click the track to jump there, drag the thumb to scroll
    const int  track_x     = list_box->x + list_box->width - LIST_BOX_SCROLLBAR_HIT;
    const bool on_scroller = ListBox_IsScrollable(list_box) && hovered && mouse_x >= track_x;
    int        thumb_y;
    int        thumb_h;
    ListBox__ThumbGeometry(list_box, &thumb_y, &thumb_h);

    if (mouse_left && !was_mouse_left && on_scroller) {
        list_box->dragging_thumb = true;
        list_box->drag_offset = (mouse_y >= thumb_y && mouse_y < thumb_y + thumb_h) ? mouse_y - thumb_y : thumb_h / 2;
    }
    if (!mouse_left) {
        list_box->dragging_thumb = false;
    }
    if (list_box->dragging_thumb) {
        const int travel = height - thumb_h;
        if (travel > 0) {
            const int top           = mouse_y - list_box->drag_offset - list_box->y;
            list_box->scroll_offset = (top * ListBox__MaxOffset(list_box) + (travel / 2)) / travel;
            ListBox__ClampScroll(list_box);
        }
        list_box->hovered_index = -1;
        list_box->armed         = false;
        return false;
    }

    list_box->hovered_index = -1;
    if (hovered && !on_scroller) {
        const int index = list_box->scroll_offset + ((mouse_y - list_box->y) / list_box->row_height);
        if (index < list_box->item_count) {
            list_box->hovered_index = index;
        }
    }

    if (mouse_left && !was_mouse_left) {
        list_box->armed = hovered;
    }

    if (!mouse_left && was_mouse_left) {
        const bool clicked = list_box->armed && list_box->hovered_index >= 0;
        list_box->armed    = false;

        if (clicked && list_box->hovered_index != list_box->selected_index) {
            list_box->selected_index = list_box->hovered_index;
            return true;
        }
    }

    return false;
}

void ListBox_Draw(const ListBox *list_box) {
    const int height = list_box->visible_rows * list_box->row_height;

    SDL_SetRenderDrawBlendMode(sdl_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(sdl_renderer, list_box->background.r, list_box->background.g, list_box->background.b,
                           list_box->background.a);
    const SDL_Rect background = {list_box->x, list_box->y, list_box->width, height};
    SDL_RenderFillRect(sdl_renderer, &background);

    // Long entries (e.g. file paths) must not spill out of the list
    const SDL_Rect clip = {list_box->x, list_box->y, list_box->width - LIST_BOX_SCROLLBAR_WIDTH - 2, height};
    SDL_RenderSetClipRect(sdl_renderer, &clip);

    for (int row = 0; row < list_box->visible_rows; row++) {
        const int index = list_box->scroll_offset + row;
        if (index >= list_box->item_count) {
            break;
        }

        const int      row_y    = list_box->y + (row * list_box->row_height);
        const SDL_Rect row_rect = {list_box->x, row_y, list_box->width - LIST_BOX_SCROLLBAR_WIDTH - 2,
                                   list_box->row_height};

        if (index == list_box->selected_index) {
            SDL_SetRenderDrawColor(sdl_renderer, 120, 95, 40, 200);
            SDL_RenderFillRect(sdl_renderer, &row_rect);
        } else if (index == list_box->hovered_index) {
            SDL_SetRenderDrawColor(sdl_renderer, 80, 70, 50, 140);
            SDL_RenderFillRect(sdl_renderer, &row_rect);
        }

        Label *label = list_box->labels[row];
        Label_SetText(label, list_box->items[index]);
        if (index == list_box->selected_index) {
            Label_SetColor(label, 0xFF, 0xE8, 0xA0, 0xFF);
        } else {
            Label_SetColor(label, 0xC7, 0xB3, 0x77, 0xFF);
        }
        Label_Draw(label, list_box->x + LIST_BOX_TEXT_PADDING_X, row_y + (list_box->row_height / 2));
    }

    SDL_RenderSetClipRect(sdl_renderer, NULL);

    // Scrollbar
    if (ListBox_IsScrollable(list_box)) {
        const int track_x = list_box->x + list_box->width - LIST_BOX_SCROLLBAR_WIDTH;
        int       thumb_y;
        int       thumb_h;
        ListBox__ThumbGeometry(list_box, &thumb_y, &thumb_h);

        const SDL_Rect track = {track_x, list_box->y, LIST_BOX_SCROLLBAR_WIDTH, height};
        const SDL_Rect thumb = {track_x + 1, thumb_y, LIST_BOX_SCROLLBAR_WIDTH - 2, thumb_h};
        SDL_SetRenderDrawColor(sdl_renderer, 40, 35, 30, 220);
        SDL_RenderFillRect(sdl_renderer, &track);
        if (list_box->dragging_thumb) {
            SDL_SetRenderDrawColor(sdl_renderer, 220, 190, 110, 255);
        } else {
            SDL_SetRenderDrawColor(sdl_renderer, 150, 125, 70, 255);
        }
        SDL_RenderFillRect(sdl_renderer, &thumb);
    }
}
