# bash completion for t-cmd

_t_cmd() {
    local cur prev
    cur="${COMP_WORDS[COMP_CWORD]}"
    prev="${COMP_WORDS[COMP_CWORD-1]}"

    case "$prev" in
        -p|--prot)
            COMPREPLY=( $(compgen -W "telnet http https" -- "$cur") )
            return 0
            ;;
        -n|--net|-i|--ip|-u|--user|-w|--pass|-d|--delay)
            COMPREPLY=()
            return 0
            ;;
    esac

    if [[ "$cur" == -* ]]; then
        COMPREPLY=( $(compgen -W "-l --listen -n --net -i --ip -p --prot -u --user -w --pass -d --delay -v --verbose -V --version -h --help" -- "$cur") )
        return 0
    fi

    COMPREPLY=( $(compgen -f -- "$cur") )
}

complete -o filenames -F _t_cmd t-cmd
