/*
    This file is part of mDNS Reflector (mdns-reflector), a lightweight and performant multicast DNS (mDNS) reflector.
    Copyright (C) 2021 Yuxiang Zhu <me@yux.im>

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#include "options.h"
#include "daemon.h"
#include "logging.h"
#include "reflection_zone.h"
#include "reflector.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <libgen.h>
#include <syslog.h>
#include <sys/param.h>

static const char *DEFAULT_PID_FILE = "/var/run/mdns-reflector/mdns-reflector.pid";

static char *copy_string(const char *value) {
    size_t len = strlen(value) + 1;
    char *copy = malloc(len);
    if (!copy)
        return NULL;
    memcpy(copy, value, len);
    return copy;
}

static char *trim(char *value) {
    while (isspace((unsigned char) *value))
        ++value;
    if (!*value)
        return value;
    char *end = value + strlen(value) - 1;
    while (end > value && isspace((unsigned char) *end))
        *end-- = '\0';
    return value;
}

static void strip_quotes(char **value) {
    size_t len = strlen(*value);
    if (len < 2)
        return;
    char quote = (*value)[0];
    if ((quote == '"' || quote == '\'') && (*value)[len - 1] == quote) {
        (*value)[len - 1] = '\0';
        ++*value;
    }
}

static bool is_empty_value(const char *value) {
    while (*value) {
        if (!isspace((unsigned char) *value))
            return false;
        ++value;
    }
    return true;
}

static int set_interfaces_spec(const char *program, struct options *options, const char *value) {
    free(options->interfaces_spec);
    options->interfaces_spec = copy_string(value);
    if (!options->interfaces_spec) {
        log_err(LOG_ERR, "%s: can't malloc", program);
        return -1;
    }
    return 0;
}

static int parse_bool_value(const char *value, bool *result) {
    if (strcasecmp(value, "1") == 0 || strcasecmp(value, "true") == 0 || strcasecmp(value, "yes") == 0 ||
        strcasecmp(value, "on") == 0) {
        *result = true;
        return 0;
    }
    if (strcasecmp(value, "0") == 0 || strcasecmp(value, "false") == 0 || strcasecmp(value, "no") == 0 ||
        strcasecmp(value, "off") == 0) {
        *result = false;
        return 0;
    }
    errno = EINVAL;
    return -1;
}

static int set_log_level(const char *value, struct options *options) {
    if (strcasecmp(value, "debug") == 0)
        options->log_level = LOG_DEBUG;
    else if (strcasecmp(value, "info") == 0)
        options->log_level = LOG_INFO;
    else if (strcasecmp(value, "warning") == 0 || strcasecmp(value, "warn") == 0)
        options->log_level = LOG_WARNING;
    else if (strcasecmp(value, "error") == 0 || strcasecmp(value, "err") == 0)
        options->log_level = LOG_ERR;
    else {
        fprintf(stderr, "Unsupported log level: %s\n", value);
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static void apply_debug_mode(struct options *options) {
    options->debug = true;
    options->foreground = true;
    options->no_pid_file = true;
    options->log_level = LOG_DEBUG;
}

static int parse_option_string(const char *program, struct options *options, const char *value);

static int apply_setting(const char *program, struct options *options, const char *key, const char *value,
                         const char *source) {
    (void) source;
    if (strncmp(key, "MDNS_REFLECTOR_", 15) == 0)
        key += 15;
    if (strcmp(key, "INTERFACES") == 0) {
        if (is_empty_value(value))
            return 0;
        return set_interfaces_spec(program, options, value);
    }
    if (strcmp(key, "LOG_LEVEL") == 0 || strcmp(key, "LOGGING_LEVEL") == 0) {
        if (is_empty_value(value))
            return 0;
        return set_log_level(value, options);
    }
    if (strcmp(key, "PID_FILE") == 0) {
        if (is_empty_value(value))
            return 0;
        snprintf(options->pid_file, MAXPATHLEN, "%s", value);
        return 0;
    }
    if (strcmp(key, "IP_VERSION") == 0) {
        if (strcmp(value, "4") == 0 || strcasecmp(value, "ipv4") == 0) {
            options->ipv4_only = true;
            options->ipv6_only = false;
            return 0;
        }
        if (strcmp(value, "6") == 0 || strcasecmp(value, "ipv6") == 0) {
            options->ipv6_only = true;
            options->ipv4_only = false;
            return 0;
        }
        if (strcasecmp(value, "both") == 0 || strcasecmp(value, "all") == 0) {
            options->ipv4_only = false;
            options->ipv6_only = false;
            return 0;
        }
        fprintf(stderr, "Unsupported IP version: %s\n", value);
        errno = EINVAL;
        return -1;
    }
    if (strcmp(key, "DEBUG") == 0 || strcmp(key, "FOREGROUND") == 0 || strcmp(key, "NO_PID_FILE") == 0 ||
        strcmp(key, "IPV4_ONLY") == 0 || strcmp(key, "IPV6_ONLY") == 0) {
        bool bool_value;
        if (parse_bool_value(value, &bool_value) == -1) {
            fprintf(stderr, "Unsupported boolean value for %s: %s\n", key, value);
            return -1;
        }
        if (strcmp(key, "DEBUG") == 0) {
            if (bool_value)
                apply_debug_mode(options);
            else
                options->debug = false;
        } else if (strcmp(key, "FOREGROUND") == 0) {
            options->foreground = bool_value;
        } else if (strcmp(key, "NO_PID_FILE") == 0) {
            options->no_pid_file = bool_value;
        } else if (strcmp(key, "IPV4_ONLY") == 0) {
            options->ipv4_only = bool_value;
        } else if (strcmp(key, "IPV6_ONLY") == 0) {
            options->ipv6_only = bool_value;
        }
        return 0;
    }
    if (strcmp(key, "EXTRA_OPTIONS") == 0 || strcmp(key, "DAEMON_ARGS") == 0 || strcmp(key, "OPTIONS") == 0) {
        if (is_empty_value(value))
            return 0;
        return parse_option_string(program, options, value);
    }
    return 0;
}

static int split_words(const char *value, char ***argv_out, int *argc_out) {
    char *copy = copy_string(value);
    if (!copy)
        return -1;
    size_t capacity = 8;
    int argc = 0;
    char **argv = malloc(capacity * sizeof(char *));
    if (!argv) {
        free(copy);
        return -1;
    }
    char *p = copy;
    for (;;) {
        while (*p && (isspace((unsigned char) *p) || *p == ','))
            *p++ = '\0';
        if (!*p)
            break;
        if ((size_t) argc == capacity) {
            capacity *= 2;
            char **new_argv = realloc(argv, capacity * sizeof(char *));
            if (!new_argv) {
                free(argv);
                free(copy);
                return -1;
            }
            argv = new_argv;
        }
        argv[argc++] = p;
        while (*p && !isspace((unsigned char) *p) && *p != ',')
            ++p;
    }
    if ((size_t) argc == capacity) {
        char **new_argv = realloc(argv, (capacity + 1) * sizeof(char *));
        if (!new_argv) {
            free(argv);
            free(copy);
            return -1;
        }
        argv = new_argv;
    }
    argv[argc] = copy;
    *argv_out = argv;
    *argc_out = argc;
    return 0;
}

static void free_split_words(char **argv, int argc) {
    if (!argv)
        return;
    free(argv[argc]);
    free(argv);
}

static int apply_short_option(const char *program, int ch, const char *value, struct options *options) {
    switch (ch) {
        case 'h':
            options->help = true;
            break;
        case 'd':
            apply_debug_mode(options);
            break;
        case 'f':
            options->foreground = true;
            break;
        case 'p':
            snprintf(options->pid_file, MAXPATHLEN, "%s", value);
            break;
        case 'n':
            options->no_pid_file = true;
            break;
        case '6':
            options->ipv6_only = true;
            break;
        case '4':
            options->ipv4_only = true;
            break;
        case 'l':
            if (set_log_level(value, options) == -1)
                return -1;
            break;
        case 'c':
            break;
        case '?':
        default:
            (void) program;
            errno = EINVAL;
            return -1;
    }
    return 0;
}

static void reset_getopt(void) {
    optind = 1;
#if defined(__APPLE__) || defined(__FreeBSD__)
    optreset = 1;
#endif
}

static int parse_options(const char *program, int argc, char *argv[], struct options *options, int *first_arg) {
    reset_getopt();
    int ch;
    while ((ch = getopt(argc, argv, "hc:dfp:n64l:")) != -1) {
        if (apply_short_option(program, ch, optarg, options) == -1)
            return -1;
    }
    *first_arg = optind;
    return 0;
}

static int parse_option_string(const char *program, struct options *options, const char *value) {
    char **tokens = NULL;
    int ntokens = 0;
    if (split_words(value, &tokens, &ntokens) == -1) {
        log_err(LOG_ERR, "%s: can't malloc", program);
        return -1;
    }
    char **argv = malloc(((size_t) ntokens + 1) * sizeof(char *));
    if (!argv) {
        free_split_words(tokens, ntokens);
        log_err(LOG_ERR, "%s: can't malloc", program);
        return -1;
    }
    argv[0] = (char *) program;
    for (int i = 0; i < ntokens; ++i)
        argv[i + 1] = tokens[i];
    int first_arg = 0;
    int r = parse_options(program, ntokens + 1, argv, options, &first_arg);
    if (r == 0 && first_arg < ntokens + 1) {
        fprintf(stderr, "ERROR: EXTRA_OPTIONS/DAEMON_ARGS must contain only options.\n");
        errno = EINVAL;
        r = -1;
    }
    free(argv);
    free_split_words(tokens, ntokens);
    return r;
}

static int parse_config_file(const char *program, struct options *options, const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) {
        log_err(LOG_ERR, "%s: can't open config file %s", program, path);
        return -1;
    }
    char line[4096];
    unsigned int line_number = 0;
    while (fgets(line, sizeof(line), file)) {
        ++line_number;
        char *setting = trim(line);
        if (!setting[0] || setting[0] == '#')
            continue;
        if (strncmp(setting, "export", 6) == 0 && isspace((unsigned char) setting[6]))
            setting = trim(setting + 6);
        char *equals = strchr(setting, '=');
        if (!equals) {
            fprintf(stderr, "%s:%u: expected KEY=VALUE\n", path, line_number);
            fclose(file);
            errno = EINVAL;
            return -1;
        }
        *equals = '\0';
        char *key = trim(setting);
        char *value = trim(equals + 1);
        strip_quotes(&value);
        if (apply_setting(program, options, key, value, path) == -1) {
            fclose(file);
            return -1;
        }
    }
    if (ferror(file)) {
        log_err(LOG_ERR, "%s: can't read config file %s", program, path);
        fclose(file);
        return -1;
    }
    fclose(file);
    return 0;
}

static int apply_env_settings(const char *program, struct options *options) {
    static const char *env_names[] = {
            "INTERFACES",
            "LOGGING_LEVEL",
            "EXTRA_OPTIONS",
            "DAEMON_ARGS",
            "MDNS_REFLECTOR_INTERFACES",
            "MDNS_REFLECTOR_LOG_LEVEL",
            "MDNS_REFLECTOR_DEBUG",
            "MDNS_REFLECTOR_FOREGROUND",
            "MDNS_REFLECTOR_NO_PID_FILE",
            "MDNS_REFLECTOR_PID_FILE",
            "MDNS_REFLECTOR_IP_VERSION",
            "MDNS_REFLECTOR_IPV4_ONLY",
            "MDNS_REFLECTOR_IPV6_ONLY",
            "MDNS_REFLECTOR_EXTRA_OPTIONS",
            "MDNS_REFLECTOR_DAEMON_ARGS",
            "MDNS_REFLECTOR_OPTIONS",
    };
    for (size_t i = 0; i < sizeof(env_names) / sizeof(env_names[0]); ++i) {
        const char *value = getenv(env_names[i]);
        if (value && apply_setting(program, options, env_names[i], value, "environment") == -1)
            return -1;
    }
    return 0;
}

static int find_config_file_arg(int argc, char *argv[], const char **path) {
    *path = getenv("MDNS_REFLECTOR_CONFIG");
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-c") == 0) {
            if (i + 1 >= argc) {
                errno = EINVAL;
                return -1;
            }
            *path = argv[++i];
        } else if (strncmp(argv[i], "-c", 2) == 0 && argv[i][2]) {
            *path = argv[i] + 2;
        }
    }
    return 0;
}

static int add_reflection_interfaces(const char *program, struct options *options, int argc, char *argv[],
                                     int first_arg) {
    for (int i = 0; i < argc - first_arg; ++i) {
        const char *arg = argv[first_arg + i];
        bool separator = strcmp(arg, "--") == 0;
        if (!options->ipv4_only && (!options->rz_list6 || separator)) {
            // new IPv6 reflection zone
            struct reflection_zone *rz6 = new_reflection_zone(options->rz_list6 ? options->rz_list6->zone_index + 1 : 0,
                                                              options->rz_list6);
            if (!rz6) {
                log_err(LOG_ERR, "%s: can't malloc", program);
                return -1;
            }
            options->rz_list6 = rz6;
        }
        if (!options->ipv6_only && (!options->rz_list4 || separator)) {
            // new IPv4 reflection zone
            struct reflection_zone *rz4 = new_reflection_zone(options->rz_list4 ? options->rz_list4->zone_index + 1 : 0,
                                                              options->rz_list4);
            if (!rz4) {
                log_err(LOG_ERR, "%s: can't malloc", program);
                return -1;
            }
            options->rz_list4 = rz4;
        }
        if (separator)
            continue;
        unsigned int ifindex = if_nametoindex(arg);
        if (!ifindex) {
            log_msg(LOG_ERR, "%s: unknown interface %s", program, arg);
            return -1;
        }
        if (!options->ipv4_only) {
            // new IPv6 reflection interface
            struct reflection_if *rif = new_reflection_if(ifindex, arg, options->rz_list6);
            if (!rif) {
                log_err(LOG_ERR, "%s: can't malloc", program);
                return -1;
            }
        }
        if (!options->ipv6_only) {
            // new IPv4 reflection interface
            struct reflection_if *rif = new_reflection_if(ifindex, arg, options->rz_list4);
            if (!rif) {
                log_err(LOG_ERR, "%s: can't malloc", program);
                return -1;
            }
        }
    }
    return 0;
}

static int add_reflection_interfaces_from_spec(const char *program, struct options *options, const char *value) {
    char **tokens = NULL;
    int ntokens = 0;
    if (split_words(value, &tokens, &ntokens) == -1) {
        log_err(LOG_ERR, "%s: can't malloc", program);
        return -1;
    }
    int r = add_reflection_interfaces(program, options, ntokens, tokens, 0);
    free_split_words(tokens, ntokens);
    return r;
}

static int parse_args(const char *program, int argc, char *argv[], struct options *options) {
    memset(options, 0, sizeof(struct options));
    strcpy(options->pid_file, DEFAULT_PID_FILE);
    options->log_level = LOG_WARNING;
    log_setlevel(options->log_level);

    const char *config_file = NULL;
    if (find_config_file_arg(argc, argv, &config_file) == -1)
        return -1;
    if (config_file && config_file[0] && parse_config_file(program, options, config_file) == -1)
        return -1;
    if (apply_env_settings(program, options) == -1)
        return -1;

    int first_arg = 0;
    if (parse_options(program, argc, argv, options, &first_arg) == -1)
        return -1;
    if (options->help)
        return 0;
    if (options->ipv6_only && options->ipv4_only) {
        fputs("ERROR: '-6' and '-4' are mutually exclusive.\n", stderr);
        return -1;
    }
    log_setlevel(options->log_level);
    if (!options->pid_file[0]) {
        strcpy(options->pid_file, DEFAULT_PID_FILE);
    }
    if (first_arg < argc) {
        if (add_reflection_interfaces(program, options, argc, argv, first_arg) == -1)
            return -1;
    } else if (options->interfaces_spec && !is_empty_value(options->interfaces_spec)) {
        if (add_reflection_interfaces_from_spec(program, options, options->interfaces_spec) == -1)
            return -1;
    }
    // Check reflection zones
    if (!options->ipv4_only && !check_reflection_zone(options->rz_list6)) {
        return -1;
    }
    if (!options->ipv6_only && !check_reflection_zone(options->rz_list4)) {
        return -1;
    }
    return 0;
}

static void usage(const char *program, FILE *file) {
    fprintf(file, "mDNS Reflector version %s\n", "0.0.1-dev");
    fputs("Copyright (C) 2021 Yuxiang Zhu <me@yux.im>\n\n", file);

    fprintf(file, "usage: %s [OPTION]... <IFNAME> <IFNAME>...\n", program);
    fprintf(file, "   or: %s [OPTION]... <IFNAME> <IFNAME>... [-- <IFNAME> <IFNAME>...]...\n", program);
    fprintf(file, "Use '--' to separate reflection zones. A mDNS packet coming from an interface will only ");
    fprintf(file, "be reflected to other interfaces within the same zone.\n");
    fprintf(file, "\n");
    fprintf(file, "Examples:\n");
    fprintf(file, "  # Reflect between eth0 and eth1\n");
    fprintf(file, "  %s eth0 eth1\n", program);
    fprintf(file, "  # Reflect 2 zones. br-lan0, br-lan1 and br-lan2 are in one zone. br-lan3 br-lan4 are in the other zone.\n");
    fprintf(file, "  %s br-lan0 br-lan1 br-lan2 -- br-lan3 br-lan4\n", program);
    fprintf(file, "\n");
    fprintf(file, "Options\n");  // hc:dfp:n64l:
    fprintf(file, " -d\tdebug mode (implies -f -n -l debug)\n");
    fprintf(file, " -f\tforeground mode\n");
    fprintf(file, " -n\tdon't create PID file\n");
    fprintf(file, " -l\tset logging level (debug, info, warning, error; default is warning)\n");
    fprintf(file, " -p\tPID file path (default is %s)\n", DEFAULT_PID_FILE);
    fprintf(file, " -c\tread KEY=VALUE settings from a config file\n");
    fprintf(file, " -4\tIPV4 only mode (disable IPv6 support)\n");
    fprintf(file, " -6\tIPV6 only mode (disable IPv4 support)\n");
    fprintf(file, " -h\tshow this help\n");
    fprintf(file, "\n");
    fprintf(file, "Environment/config keys\n");
    fprintf(file, " MDNS_REFLECTOR_INTERFACES=\"eth0 eth1 [-- eth2 eth3]\"\n");
    fprintf(file, " MDNS_REFLECTOR_LOG_LEVEL=debug|info|warning|error\n");
    fprintf(file, " MDNS_REFLECTOR_FOREGROUND=true|false\n");
    fprintf(file, " MDNS_REFLECTOR_NO_PID_FILE=true|false\n");
    fprintf(file, " MDNS_REFLECTOR_IP_VERSION=4|6|both\n");
    fprintf(file, " MDNS_REFLECTOR_CONFIG=/path/to/mdns-reflector.conf\n");
    fprintf(file, "\n");
    fprintf(file, "See https://github.com/vfreex/mdns-reflector for updates, bug reports, and answers\n");


}

int main(int argc, char *argv[]) {
    char program[MAXPATHLEN];
    snprintf(program, sizeof(program), "%s", basename(argv[0]));
    struct options options;

    if (parse_args(program, argc, argv, &options) == -1) {
        fprintf(stderr, "\nRun '%s -h' for help.\n", program);
        return EXIT_FAILURE;
    }

    if (options.help) {
        usage(program, stdout);
        return EXIT_SUCCESS;
    }

    if (!options.foreground) {
        daemonize(program);
    }

    if (!options.no_pid_file) {
        int already_running = create_and_lock_pid_file(options.pid_file);
        if (already_running < 0) {
            log_err(LOG_ERR, "%s: can't create PID file %s", program, options.pid_file);
            return EXIT_FAILURE;
        } else if (already_running) {
            log_msg(LOG_ERR, "%s: another instance is running", program);
            return EXIT_FAILURE;
        }
    }

    int r = run_event_loop(&options);
    return r;
}
