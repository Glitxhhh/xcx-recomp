// Co-op: the built-in add-on (coop_addon.c, docs/sim-online/addon.md). Read at start; the F1 menu shows none of them
// yet, and they have no section and no xcx.ini.example line until a room shares the world. Rows:
// runtime/cfg_rows/README.md.
CFG_ROW("COOP_ADDON", NULL, "0", "0|1", RESTART)   // 1: the built-in co-op add-on registers (Online mode Co-op, Hybrid)
CFG_CREDIT("COOP_ADDON", NULL, "m90403", NULL)
CFG_ROW("COOP_PORT", NULL, "0", "0..65535", RESTART)   // the port of a room this game creates; 0: any free port
CFG_CREDIT("COOP_PORT", NULL, "m90403", NULL)
CFG_ROW("COOP_NETWORK", NULL, "0", "0|1", RESTART)   // 1: a room this game creates is open to other computers
CFG_CREDIT("COOP_NETWORK", NULL, "m90403", NULL)
CFG_ROW("COOP_ADDRESS", NULL, "", NULL, RESTART)   // more addresses for the invite: a.b.c.d[:port], ...
CFG_CREDIT("COOP_ADDRESS", NULL, "m90403", NULL)
CFG_ROW("COOP_SECRET", NULL, "", NULL, RESTART)   // the room's secret, 8 letters and digits; unset: a new one each time
CFG_CREDIT("COOP_SECRET", NULL, "m90403", NULL)
CFG_ROW("COOP_START", NULL, "", NULL, RESTART)   // a room with no card: create, or a passcode to join
CFG_CREDIT("COOP_START", NULL, "m90403", NULL)
