/* fork_mods.inc -- this fork's mods (src/mods_builtin.c includes it): one line each in both lists,
 * in the order they draw. SDL only. */
extern const ModDef ModDef_freekickcarrier;
extern const ModDef ModDef_arquero;
extern const ModDef ModDef_festejos;

#define FORK_MOD_LIST \
    MOD_SDL(ModDef_freekickcarrier) \
    MOD_SDL(ModDef_festejos) \
    MOD_SDL(ModDef_arquero)
