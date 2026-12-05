/*
 * Test-only fixture compiled solely into uninstalled test_export_visibility_shared.
 * Verifies that unannotated internal symbols stay hidden from ELF/PE dynamic export tables.
 */
int arcx_internal_build_marker(void);

int arcx_internal_build_marker(void) {
    return 101;
}
