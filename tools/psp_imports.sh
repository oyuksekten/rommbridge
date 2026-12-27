#!/bin/sh
# Checks how a PSP program is linked to the PSP's functions. A wrong link still builds and starts, and then every such call fails or
# does something else. psp/build.sh runs it; it only reads.
#   sh tools/psp_imports.sh rommbridge.elf   all checks, after psp-fixup-imports. Needs psp-nm for the functions' names
#   sh tools/psp_imports.sh EBOOT.PBP        the file that goes to the PSP. It has no names, so only what doesn't need them
#
# A program has a list of libraries. Each names a row of ids (.rodata.sceNid) and a row of stubs (.sceStub.text, 8 bytes each), and the
# PSP writes the function with the nth id into the nth stub. So every id and every stub belongs to exactly one library.
# The custom firmware's ids are the start of the SHA-1 of the function's name, so for those the name behind each stub is checked too. Its
# libraries have to be weak: the PSP doesn't start a program when a library that isn't weak is missing.
set -e
file=$1
[ -f "$file" ] || { echo "psp_imports.sh: no file '$file'" >&2; exit 2; }
bytes() { dd if="$file" bs=1 skip="$1" count="$2" 2>/dev/null; }  # it doesn't read what is before them
words() { bytes "$1" "$2" | od -An -v -tu4 -w4 | tr -d ' '; }  # one number a line
half() { bytes "$1" 2 | od -An -v -tu2 | tr -d ' '; }
text() { bytes "$1" 64 | tr '\0' '\n' | head -n 1; }

base=0 names=yes
if [ "$(words 0 4)" = 1346523136 ]; then  # "\0PBP"
    base=$(words 32 4) names=no
fi
[ "$(words "$base" 4)" = 1179403647 ] || { echo "psp_imports.sh: no program in '$file'" >&2; exit 2; }  # "\177ELF"
table=$((base + $(words $((base + 32)) 4))) sections=$(half $((base + 48))) strings=$(half $((base + 50)))
strings=$((base + $(words $((table + strings * 40 + 16)) 4)))

stubs= ids= libraries= i=0
while [ $i -lt "$sections" ]; do
    set -- $(words $((table + i * 40)) 24)  # name, type, flags, address, place in the file, size
    case $(text $((strings + $1))) in
        .sceStub.text) stubs="$4 $6" ;;
        .rodata.sceNid) ids="$4 $6" idsAt=$((base + $5)) idsSize=$6 ;;
        .lib.stub) libraries=$((base + $5)) librariesSize=$6 ;;
        .rodata.sceResident) names0=$4 namesAt=$((base + $5)) ;;
    esac
    i=$((i + 1))
done
[ "$stubs" ] && [ "$ids" ] && [ "$libraries" ] && [ "$namesAt" ] || { echo "psp_imports.sh: the lists are missing in '$file'" >&2; exit 2; }

# One line for each library: its name, how many functions, where its ids and its stubs begin, whether it is weak (the flag 8).
list=$(
    set -- $(words "$libraries" "$librariesSize")
    while [ $# -ge 5 ]; do
        length=$(($3 & 255))
        [ $length -ge 5 ] && [ $length -le $# ] || { echo "? 0 0 0 0"; break; }
        echo "$(text $(($1 - names0 + namesAt))) $(($3 >> 16)) $4 $5 $((($2 >> 16 & 8) / 8))"
        shift $length
    done
)
found=$(
    {
        echo "stubs $stubs"
        echo "ids $ids"
        echo "$list" | sed 's/^/library /'
        words "$idsAt" "$idsSize" | sed 's/^/id /'
        if [ $names = yes ]; then psp-nm -t d "$file" | sed -n 's/^\([0-9]*\) T \(.*\)$/name \1 \2/p'; fi
    } | awk -v names=$names '
        function bad(what) { print "FAIL " what }
        function hex(value) { return sprintf("0x%04x%04x", int(value / 65536), value % 65536) }  # busybox has no %x above 2^31
        # Gives library l its `count` ids or stubs, which begin at `from` and have `size` bytes each.
        function take(owner, first, bytes, from, count, size, what,    at, n, told) {
            for (n = 0; n < count; n++) {
                at = from + n * size
                if (at < first || at >= first + bytes || (at - first) % size) { bad(library[l] ": " what " " n " is outside the list"); return }
                if (at in owner && !told++) bad(library[l] " and " library[owner[at]] " share " what "s")
                owner[at] = l; number[what, at] = n
            }
        }
        $1 == "stubs" { stubs = $2 + 0; stubBytes = $3 + 0 }
        $1 == "ids" { ids = $2 + 0; idBytes = $3 + 0 }
        $1 == "library" { l = ++libraries; library[l] = $2; count[l] = $3 + 0; idsOf[l] = $4 + 0; stubsOf[l] = $5 + 0; weak[l] = $6 + 0 }
        $1 == "id" { id[ids + 4 * read++] = $2 + 0 }
        $1 == "name" && $2 + 0 >= stubs && $2 + 0 < stubs + stubBytes { name[$2 + 0] = $3; named++ }
        END {
            for (l = 1; l <= libraries; l++) {
                if (library[l] in seen) bad(library[l] " is there twice")
                if ((library[l] == "SystemCtrlForUser" || library[l] == "KUBridge") && !weak[l]) bad(library[l] " is not weak")
                seen[library[l]] = 1; total += count[l]
                take(idOwner, ids, idBytes, idsOf[l], count[l], 4, "id")
                take(stubOwner, stubs, stubBytes, stubsOf[l], count[l], 8, "stub")
            }
            if (total != idBytes / 4 || total != stubBytes / 8)
                bad("the libraries have " total " functions, but there are " idBytes / 4 " ids and " stubBytes / 8 " stubs")
            for (at = ids; at < ids + idBytes; at += 4) if (!(at in idOwner)) bad("id " hex(id[at]) " belongs to no library")
            for (at = stubs; at < stubs + stubBytes; at += 8) {
                if (!(at in stubOwner)) bad(sprintf("the stub at 0x%x belongs to no library", at) (at in name ? ": " name[at] : ""))
                if (names == "yes" && !(at in name)) bad(sprintf("the stub at 0x%x has no name", at))
                l = stubOwner[at]
                ours = library[l] == "SystemCtrlForUser" || library[l] == "KUBridge"
                if (ours || name[at] ~ /^(sctrl|ku[A-Z])/)
                    print "FUNCTION " (l ? library[l] : "-") " " (l ? hex(id[idsOf[l] + 4 * number["stub", at]]) : "none") " " (at in name ? name[at] : "?")
            }
            print "COUNT " libraries " libraries, " total " functions"
        }'
)
faults=$(echo "$found" | sed -n 's/^FAIL //p')
functions=$(echo "$found" | sed -n 's/^FUNCTION //p')
wrong=$(
    if [ $names = yes ]; then
        echo "$functions" | while read -r library id name; do
            [ "$name" ] || continue
            right=$(printf %s "$name" | sha1sum | sed 's/^\(..\)\(..\)\(..\)\(..\).*/0x\4\3\2\1/')
            case $library in SystemCtrlForUser | KUBridge) ;; *) echo "$name is not linked to the custom firmware but to '$library'"; continue ;; esac
            [ "$id" = "$right" ] || echo "$name has the id $id, not $right"
        done
    fi
)
echo "$file: $(echo "$found" | sed -n 's/^COUNT //p')"
if [ "$functions" ]; then echo "$functions" | sed 's/^/  /'; fi
if [ "$faults$wrong" ]; then
    printf '%s\n' "$faults" "$wrong" | sed -n 's/^./  WRONG: &/p' >&2
    echo "The program's calls into the PSP are linked wrongly. Is a library's stub made in two places?" >&2
    exit 1
fi
