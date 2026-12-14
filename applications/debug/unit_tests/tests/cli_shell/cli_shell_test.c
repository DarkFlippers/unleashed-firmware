#include <furi.h>
#include <toolbox/pipe.h>
#include <toolbox/cli/cli_registry.h>
#include <toolbox/cli/shell/cli_shell.h>
#include <toolbox/cli/shell/cli_shell_line.h>

#include "../test.h" // IWYU pragma: keep

static void cli_shell_test_motd(void* context) {
    UNUSED(context);
}

static void cli_shell_test_press(CliShellLine* line, CliKey key) {
    CliKeyCombo combo = {.modifiers = CliModKeyNo, .key = key};
    for(size_t i = 0; i < cli_shell_line_key_combo_set.count; i++) {
        const CliShellKeyComboRecord* record = &cli_shell_line_key_combo_set.records[i];
        if(record->combo.modifiers == combo.modifiers && record->combo.key == combo.key) {
            record->action(combo, line);
            return;
        }
    }
    cli_shell_line_key_combo_set.fallback(combo, line);
}

static void cli_shell_test_type(CliShellLine* line, const char* text) {
    for(; *text; text++)
        cli_shell_test_press(line, (CliKey)*text);
}

MU_TEST(cli_shell_line_whitespace_only_line) {
    CliRegistry* registry = cli_registry_alloc();
    PipeSideBundle bundle = pipe_alloc(16, 1);
    CliShell* shell = cli_shell_alloc(cli_shell_test_motd, NULL, bundle.bobs_side, registry, NULL);
    CliShellLine* line = cli_shell_line_alloc(shell);

    // submitting a line made of spaces only must leave an empty line with the
    // cursor at the start
    cli_shell_test_type(line, "  ");
    cli_shell_test_press(line, CliKeyCR);
    mu_assert_int_eq(0, furi_string_size(cli_shell_line_get_editing(line)));
    mu_assert_int_eq(0, cli_shell_line_get_line_position(line));

    // the next input must be appended normally
    cli_shell_test_type(line, "uptime");
    mu_assert_string_eq("uptime", furi_string_get_cstr(cli_shell_line_get_editing(line)));
    mu_assert_int_eq(6, cli_shell_line_get_line_position(line));

    cli_shell_line_free(line);
    cli_shell_free(shell);
    pipe_free(bundle.alices_side);
    pipe_free(bundle.bobs_side);
    cli_registry_free(registry);
}

MU_TEST_SUITE(test_cli_shell_suite) {
    MU_RUN_TEST(cli_shell_line_whitespace_only_line);
}

int run_minunit_test_cli_shell(void) {
    MU_RUN_SUITE(test_cli_shell_suite);
    return MU_EXIT_CODE;
}

TEST_API_DEFINE(run_minunit_test_cli_shell)
