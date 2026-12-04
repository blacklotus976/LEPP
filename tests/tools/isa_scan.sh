#!/bin/bash
# isa_scan.sh <file.obj|file.dll>... : does this code run on ANY 64-bit CPU (plain SSE2)?
# Lists every instruction that needs more: AVX/AVX2/AVX-512 (VEX "v" forms, ymm/zmm), FMA, BMI1/2, LZCNT/POPCNT,
# SSE3/SSSE3/SSE4.x. A hit is SAFE when its function first checks the CPU itself (MSVC's auto-vectoriser and the C
# runtime's vector maths do: "cmp [__isa_available]" and a plain branch). Exit code = the number of UNSAFE functions.
# Use .obj files for function names (a DLL has none: it is reported as one block, guarded or not by address only).
export MSYS_NO_PATHCONV=1
DB=$(ls "/c/Program Files/Microsoft Visual Studio"/*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/dumpbin.exe | tail -1)
bad=0
for f in "$@"; do
  r=$("$DB" /disasm:nobytes "$f" | awk '
    function flush() { if (hits > 0) { if (guard) safe += hits; else { unsafe += hits; nf++; print "  UNSAFE " hits "  " fn } } hits = 0; guard = 0 }
    /^[^ ].*\(/ || /^[^ ].*:$/ { flush(); fn = $0; next }
    /__isa_available|_Avx2WmemEnabled/ { guard = 1 }
    { ins = $2; line = tolower($0) }
    (ins ~ /^v[a-z]/ && ins !~ /^ver[rw]$/) || line ~ /[yz]mm[0-9]/ \
      || ins ~ /^(andn|bextr|blsi|blsmsk|blsr|bzhi|mulx|pdep|pext|rorx|sarx|shlx|shrx|tzcnt|lzcnt|popcnt|movbe)$/ \
      || ins ~ /^(addsubp|haddp|hsubp|lddqu|movddup|movshdup|movsldup|pabs|palignr|phadd|phsub|pmaddubsw|pmulhrsw|pshufb|psign|blendp|blendvp|dpp|extractps|insertps|movntdqa|mpsadbw|packusdw|pblend|pcmpeqq|pcmpgtq|pcmp[ei]str|pextr[bdq]|phminposuw|pinsr[bdq]|pmaxs[bd]|pmaxu[wd]|pmins[bd]|pminu[wd]|pmovsx|pmovzx|pmuldq|pmulld|ptest|round[ps][sd]|crc32)/ { hits++ }
    END { flush(); printf "  needs more than SSE2: %d behind a CPU check, %d UNSAFE (%d functions)\n", safe + 0, unsafe + 0, nf + 0; exit (nf > 0) }')
  st=$?
  echo "== $f"; echo "$r" | tail -30
  bad=$((bad + st))
done
exit $bad
