#ifndef PCM4_PANEL_CONFIG_H
#define PCM4_PANEL_CONFIG_H
/* The phone's stream dimensions can differ from the physical LVDS output. */
#ifndef PCM4_PANEL_W
#define PCM4_PANEL_W 448
#define PCM4_PANEL_H 448
#endif
#define PCM4_PANEL_CONFIG { PCM4_CFG_OUTPUT, PCM4_PANEL_W, PCM4_PANEL_H, PCM4_CFG_PRIORITY, PCM4_CFG_LAYER, \
    {PCM4_CFG_WIDTH, PCM4_CFG_HEIGHT, PCM4_CFG_FPS}, {0, 0, PCM4_PANEL_W, PCM4_PANEL_H} }
#endif
