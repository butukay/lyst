#!/usr/bin/env bash

# The final call keeps an incomplete download from starting the installation.
main() {
    set -euo pipefail

    local -a options=(--no-integrate)
    local arg integrate=false start=true
    for arg in "$@"; do
        case "$arg" in
            --integrate) integrate=true ;;
            --no-start) start=false ;;
            -h|--help)
                printf '%s\n' 'Usage: bash install.sh [--integrate] [--no-start]'
                return
                ;;
            *) fail "Unknown option: $arg" ;;
        esac
    done
    if "$integrate"; then
        options=()
    fi
    if ! "$start" || [[ -z ${WAYLAND_DISPLAY:-} ]]; then
        options+=(--no-start)
    fi

    [[ $(uname -s) == Linux ]] || fail 'Lyst requires Linux.'
    (( EUID != 0 )) || fail 'Run as your regular user. The installer uses sudo for system packages if needed.'
    for arg in curl tar flock; do
        command -v "$arg" >/dev/null || fail "Install $arg and run this command again."
    done

    if ! check_build_env 2>/dev/null; then
        install_dependencies
        check_build_env || fail 'Lyst needs a C++20 compiler, CMake, pkg-config, GTK 3, GTK Layer Shell, and librsvg.'
    fi

    local root=${XDG_DATA_HOME:-"$HOME/.local/share"}/lyst
    local source="$root/source"
    mkdir -p -- "$root"
    local lock
    exec {lock}>"$root/install.lock"
    flock -n "$lock" || fail 'Another Lyst installation is already running.'

    if [[ -e $source || -L $source ]]; then
        [[ ! -L $source && -f $source/.lyst-managed ]] || fail "$source already exists and is not managed by this installer."
    fi

    local stage cleanup_command
    stage=$(mktemp -d "$root/.install.XXXXXXXX")
    printf -v cleanup_command 'cleanup_install "$?" %q %q' "$stage" "$source"
    trap "$cleanup_command" EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    local tag=${LYST_VERSION:-}
    if [[ -z $tag ]]; then
        local release_url
        release_url=$(curl --fail --silent --show-error --location --retry 2 \
            -o /dev/null -w '%{url_effective}' \
            'https://github.com/butukay/lyst/releases/latest')
        tag=${release_url##*/}
        [[ -n $tag && $tag != latest && $tag != releases ]] ||
            fail 'Failed to resolve the latest Lyst release.'
    fi
    curl --fail --silent --show-error --location --retry 2 \
        "https://github.com/butukay/lyst/archive/refs/tags/${tag}.tar.gz" \
        --output "$stage/source.tar.gz"
    mkdir -- "$stage/source"
    tar -xzf "$stage/source.tar.gz" -C "$stage/source" --strip-components=1
    [[ -f $stage/source/CMakeLists.txt && -f $stage/source/scripts/install ]] ||
        fail 'The downloaded archive is missing Lyst files.'
    touch -- "$stage/source/.lyst-managed"

    if [[ -d $source ]]; then
        mv -T -- "$source" "$stage/previous"
    fi
    mv -T -- "$stage/source" "$source"
    bash "$source/scripts/install" "${options[@]}"
    printf '\nOpen Lyst with "%s toggle" in a compatible Wayland session.\n' "$HOME/.local/bin/lyst"
    cleanup_install 0 "$stage" "$source"
    trap - EXIT INT TERM
}

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

check_build_env() {
    command -v cmake >/dev/null || return 1
    command -v pkg-config >/dev/null || return 1
    (command -v g++ >/dev/null || command -v clang++ >/dev/null) || return 1
    for mod in gtk+-3.0 gtk-layer-shell-0 gio-unix-2.0 cairo gdk-pixbuf-2.0 pango; do
        pkg-config --exists "$mod" || return 1
    done
}

install_dependencies() {
    local ID= ID_LIKE=
    if [[ -r /etc/os-release ]]; then
        . /etc/os-release
    fi

    local -a setup=() sudo_env=() install
    case " $ID $ID_LIKE " in
        *' arch '*)
            install=(pacman -S --needed --noconfirm cmake ninja gcc pkgconf gtk3 gtk-layer-shell librsvg)
            ;;
        *' debian '*|*' ubuntu '*)
            setup=(apt-get update)
            sudo_env=(DEBIAN_FRONTEND=noninteractive)
            install=(apt-get install -y --no-install-recommends cmake ninja-build g++ pkg-config
                libgtk-3-dev libgtk-layer-shell-dev librsvg2-common)
            ;;
        *' fedora '*)
            install=(dnf install -y cmake ninja-build gcc-c++ pkgconf-pkg-config
                gtk3-devel gtk-layer-shell-devel librsvg2)
            ;;
        *)
            fail 'Install CMake, a C++20 compiler, pkg-config, GTK 3 dev headers, GTK Layer Shell dev headers, and librsvg, then run again.'
            ;;
    esac
    command -v "${install[0]}" >/dev/null || fail "Package manager unavailable: ${install[0]}"
    command -v sudo >/dev/null || fail "Install the system packages as an administrator: ${install[*]}"
    if (( ${#setup[@]} )); then
        sudo "${setup[@]}" </dev/null
    fi
    sudo "${sudo_env[@]}" "${install[@]}" </dev/null
}

cleanup_install() {
    local status=$1 stage=$2 source=$3
    if (( status != 0 )) && [[ -d $stage/previous ]]; then
        if [[ -d $source ]]; then
            mv -T -- "$source" "$stage/failed" ||
                fail "Previous installation is saved at $stage/previous"
        fi
        mv -T -- "$stage/previous" "$source" ||
            fail "Previous installation is saved at $stage/previous"
    fi
    rm -rf -- "$stage"
}

main "$@"
