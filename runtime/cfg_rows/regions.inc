// Map regions a game-file mod adds with data (runtime/regions.c, docs/regions.md).
// Rows: runtime/cfg_rows/README.md.
CFG_KEY("REGION_TABLES")   // read with cfg_get once a boot; "0" turns the lookup and the mods' map tiles off
CFG_KEY("FAR_ZONE")       // read once a boot; "0" turns mods' charts past the world raster off (runtime/far_zone.c)
