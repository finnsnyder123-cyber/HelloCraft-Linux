#!/usr/bin/env bash
# launchers.sh - finds the Minecraft launchers on this machine and puts the HelloCraft mod into the ones it can.
#
# Sourced by the other scripts (install_linux.sh, doctor.sh, the window); not run on its own.
#
# Every launcher keeps its instances in its own place, so each one needs its own little bit of knowledge:
#
#   Prism Launcher      <data>/instances/<name>/minecraft/mods           data: ~/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher,
#                                                                              ~/.local/share/PrismLauncher, ~/.config/PrismLauncher
#   MultiMC             <data>/instances/<name>/minecraft/mods           data: ~/.local/share/multimc, ~/.multimc
#   ATLauncher          <data>/instances/<name>/mods                     data: ~/.local/share/ATLauncher, ~/.ATLauncher
#   GDLauncher          <data>/instances/<name>/mods                     data: ~/.config/gdlauncher_next, ~/.gdlauncher
#   Modrinth App        <data>/profiles/<name>/mods                      data: ~/.config/ModrinthApp, ~/.var/app/com.modrinth.ModrinthApp/data/ModrinthApp
#   CurseForge          <data>/Instances/<name>/mods                     data: ~/.var/app/net.curseforge.CurseForge/data/CurseForge, ~/.local/share/CurseForge
#   Hello Minecraft!    <data>/versions/<name>/mods                      data: ~/.hmcl, ~/.config/hmcl
#   the vanilla launcher ~/.minecraft/mods                               (the shared folder - one place for all versions)
#
# A launcher is only touched if its data folder exists AND it has at least one instance with a mods folder. What gets
# written is the mod jar (and Fabric API when it is bundled); nothing is deleted, and an existing file of the same
# name is only replaced if it is the same mod (hnmc-*.jar).

# launchers_list -> one line per launcher found: "name<TAB>data_dir"
launchers_list() {
    local d
    # Prism Launcher
    for d in "$HOME/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher" "$HOME/.local/share/PrismLauncher" \
             "$HOME/.config/PrismLauncher"; do
        [ -d "$d" ] && { printf 'Prism Launcher\t%s\n' "$d"; break; }
    done
    # MultiMC
    for d in "$HOME/.local/share/multimc" "$HOME/.multimc"; do
        [ -d "$d" ] && { printf 'MultiMC\t%s\n' "$d"; break; }
    done
    # ATLauncher
    for d in "$HOME/.local/share/ATLauncher" "$HOME/.ATLauncher"; do
        [ -d "$d" ] && { printf 'ATLauncher\t%s\n' "$d"; break; }
    done
    # GDLauncher
    for d in "$HOME/.config/gdlauncher_next" "$HOME/.gdlauncher"; do
        [ -d "$d" ] && { printf 'GDLauncher\t%s\n' "$d"; break; }
    done
    # Modrinth App
    for d in "$HOME/.config/ModrinthApp" "$HOME/.var/app/com.modrinth.ModrinthApp/data/ModrinthApp"; do
        [ -d "$d" ] && { printf 'Modrinth App\t%s\n' "$d"; break; }
    done
    # CurseForge
    for d in "$HOME/.var/app/net.curseforge.CurseForge/data/CurseForge" "$HOME/.local/share/CurseForge"; do
        [ -d "$d" ] && { printf 'CurseForge\t%s\n' "$d"; break; }
    done
    # Hello Minecraft! Launcher
    for d in "$HOME/.hmcl" "$HOME/.config/hmcl"; do
        [ -d "$d" ] && { printf 'Hello Minecraft! Launcher\t%s\n' "$d"; break; }
    done
    # the vanilla launcher's shared mods folder
    [ -d "$HOME/.minecraft" ] && printf 'Minecraft launcher\t%s\n' "$HOME/.minecraft"
    return 0
}

# launcher_instance_dirs "<name>" "<data>" -> the mods folders of that launcher's instances, one per line
launcher_instance_dirs() {
    local name="$1" data="$2" d
    case "$name" in
        "Prism Launcher"|"MultiMC")
            for d in "$data"/instances/*/minecraft/mods "$data"/instances/*/.minecraft/mods; do [ -d "$d" ] && printf '%s\n' "$d"; done ;;
        "ATLauncher"|"GDLauncher"|"CurseForge")
            for d in "$data"/instances/*/mods "$data"/Instances/*/mods; do [ -d "$d" ] && printf '%s\n' "$d"; done ;;
        "Modrinth App")
            for d in "$data"/profiles/*/mods; do [ -d "$d" ] && printf '%s\n' "$d"; done ;;
        "Hello Minecraft! Launcher")
            for d in "$data"/versions/*/mods; do [ -d "$d" ] && printf '%s\n' "$d"; done ;;
        "Minecraft launcher")
            [ -d "$data/mods" ] && printf '%s\n' "$data/mods" ;;
    esac
    return 0
}

# launchers_mods_dirs -> every mods folder of every launcher found, one per line
launchers_mods_dirs() {
    local name data
    launchers_list | while IFS=$'\t' read -r name data; do
        launcher_instance_dirs "$name" "$data"
    done
}

# is_fabric_instance <mods dir> -> 0 when the instance is a Fabric one.
# A Fabric instance has fabric-loader-*.jar in its mods folder or a fabric-loader version in its mmc-pack.json (Prism
# and MultiMC) / profile json. The mod is a Fabric mod: dropping it into a Forge or NeoForge instance would only make
# that instance fail to load, so those are skipped and listed.
is_fabric_instance() {
    local moddir="$1" inst
    inst="$(dirname "$moddir")"                    # .../minecraft or the profile folder
    [ -d "$moddir" ] || return 1
    ls "$moddir"/fabric-loader-*.jar >/dev/null 2>&1 && return 0
    ls "$moddir"/*fabric-api*.jar >/dev/null 2>&1 && return 0
    # a Forge/NeoForge instance says so in its own files or in a jar name: never put a Fabric mod in one
    for f in "$inst/mmc-pack.json" "$inst/profile.json" "$inst/instance.json" "$inst/modrinth.index.json"; do
        [ -f "$f" ] && grep -Eqi 'forge|neoforge' "$f" 2>/dev/null && return 1
    done
    ls "$moddir" 2>/dev/null | grep -Eqi 'neoforge|forge' && return 1
    for f in "$inst/mmc-pack.json" "$inst/profile.json" "$inst/instance.json" "$inst/modrinth.index.json"; do
        [ -f "$f" ] && grep -qi 'fabric' "$f" 2>/dev/null && return 0
    done
    # Modrinth App keeps no per-profile json: its mods folder is the only clue, and Fabric mods there carry
    # "+fabric" or "-fabric" in their file names.
    ls "$moddir" 2>/dev/null | grep -qi 'fabric' && return 0
    return 1
}

# launchers_install <jar> [<fabric-api jar>] [--dry-run] [--all]
# Copies the jars into each Fabric instance's mods folder (or every instance with --all). Prints what it did.
launchers_install() {
    local jar="$1" api="${2:-}" dry="${3:-}" all=0 name data moddir n=0
    [ "${4:-}" = "--all" ] && all=1
    launchers_list | while IFS=$'\t' read -r name data; do
        while IFS= read -r moddir; do
            [ -n "$moddir" ] || continue
            if [ "$all" = 0 ] && ! is_fabric_instance "$moddir"; then
                printf '    skipped (not Fabric): %s\n' "$moddir"
                continue
            fi
            if [ "$dry" = 1 ]; then
                printf '    would copy %s into %s\n' "$(basename "$jar")" "$moddir"
                [ -n "$api" ] && [ -f "$api" ] && printf '    would copy %s into %s\n' "$(basename "$api")" "$moddir"
            else
                cp -f "$jar" "$moddir/" 2>/dev/null && printf '    %s: %s\n' "$name" "$moddir"
                [ -n "$api" ] && [ -f "$api" ] && cp -f "$api" "$moddir/" 2>/dev/null
            fi
            n=$((n+1))
        done < <(launcher_instance_dirs "$name" "$data")
    done
    return 0
}

# launchers_fabric_dirs -> the mods folders of the Fabric instances only
launchers_fabric_dirs() {
    local moddir
    launchers_mods_dirs | while IFS= read -r moddir; do
        [ -n "$moddir" ] && is_fabric_instance "$moddir" && printf '%s\n' "$moddir"
    done
}
