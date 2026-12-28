/*
 * PCM4 app framework, Host API level 1. GPL-3.0-only.
 */
package local.pcm4.api;

/**
 * The app's page: 800 x 410 pixels over the CarPlay settings page (the stock
 * bottom bar below it stays). Keep x < 60, y < 50 free: the stock back arrow
 * is there. Back always closes the app; the app never sees it.
 *
 * Items are added once and changed by id. Calls may come from any app thread;
 * they are collected and drawn on the HMI thread after commit(). Limits: 200
 * items, 32 pictures, a picture at most 262144 bytes of PNG, a text at most
 * 200 characters. Over a limit: IllegalStateException / IllegalArgumentException.
 */
public interface Surface {
    int WIDTH = 800, HEIGHT = 410;
    /** Text sizes (stock regular fonts 20, 24, 26 and 40 pixels). */
    int SMALL = 0, NORMAL = 1, MEDIUM = 2, LARGE = 3;
    int LEFT = 0, CENTER = 1, RIGHT = 2;
    /** Colours as 0xAARRGGBB. */
    int WHITE = 0xFFFFFFFF, GREY = 0xFF9A9CA1, LIGHT = 0xFFC4C6CA, AMBER = 0xFFFFB020, RED = 0xFFE0302A;

    /** A text item; returns its id. */
    int addText(int x, int y, int w, int h, int size, int align, int color, String text);

    /** A picture item from PNG bytes; returns its id. */
    int addPicture(int x, int y, int w, int h, byte[] png);

    void setText(int id, String text);

    void setColor(int id, int color);

    void setPicture(int id, byte[] png);

    void setVisible(int id, boolean visible);

    /** The title bar text; null puts back the page title. */
    void setTitle(String title);

    /** Draws every change since the last commit in one frame. */
    void commit();

    /** Touch (and rotary, where has(ROTARY)) for this page; null for none. */
    void setInput(Input input);
}
