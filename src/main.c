#include "bushell.h"

int main(void)
{
    char line[LINE_BUF_SIZE];

    /* Initialize the file system */
    init_filesystem();

    while (1) {
        /* Enter the prompt with the current working directory */
        print_prompt();
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            break;
        }

        /* Parse the line and execute the command (return 1 if exit is received) */
        if (parse_and_execute(line)) {
            break;
        }
    }

    /* Free all dynamically allocated memory (for Valgrind) */
    free_filesystem();
    return 0;
}

