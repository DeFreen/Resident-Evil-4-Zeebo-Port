param([Parameter(Mandatory=$true)][string]$ElfPath)
$ErrorActionPreference = 'Stop'
$resolvedPath = [System.IO.Path]::GetFullPath($ElfPath)
$bytes = [System.IO.File]::ReadAllBytes($resolvedPath)
if ($bytes.Length -lt 52 -or $bytes[0] -ne 0x7f -or $bytes[1] -ne 0x45 -or $bytes[2] -ne 0x4c -or $bytes[3] -ne 0x46) {
    throw "Not an ELF file: $resolvedPath"
}
if ($bytes[4] -ne 1 -or $bytes[5] -ne 1) {
    throw 'Expected a 32-bit little-endian ELF file.'
}
$sectionOffset = [BitConverter]::ToUInt32($bytes, 32)
$sectionEntrySize = [BitConverter]::ToUInt16($bytes, 46)
$sectionCount = [BitConverter]::ToUInt16($bytes, 48)
if ($sectionEntrySize -lt 40 -or $sectionOffset + ($sectionEntrySize * $sectionCount) -gt $bytes.Length) {
    throw 'Invalid ELF section table.'
}
$removedV4bx = 0
$removedNone = 0
$normalizedExidx = 0
for ($section = 0; $section -lt $sectionCount; $section++) {
    $header = [int]($sectionOffset + ($section * $sectionEntrySize))
    $type = [BitConverter]::ToUInt32($bytes, $header + 4)
    # elf2mod only maps SHT_PROGBITS/SHT_NOBITS into PT_LOAD segments.
    # ARM unwind index bytes already reside in PT_LOAD; expose them as data.
    if ($type -eq 0x70000001) {
        [Array]::Copy([BitConverter]::GetBytes([uint32]1), 0, $bytes, $header + 4, 4)
        $normalizedExidx++
        continue
    }
    if ($type -ne 4 -and $type -ne 9) { continue }
    $dataOffset = [BitConverter]::ToUInt32($bytes, $header + 16)
    $dataSize = [BitConverter]::ToUInt32($bytes, $header + 20)
    $entrySize = [BitConverter]::ToUInt32($bytes, $header + 36)
    if ($entrySize -lt 8 -or $dataOffset + $dataSize -gt $bytes.Length -or ($dataSize % $entrySize) -ne 0) {
        throw "Invalid relocation section at index $section."
    }
    $writeOffset = [int]$dataOffset
    for ($entry = 0; $entry -lt $dataSize; $entry += $entrySize) {
        $entryOffset = [int]($dataOffset + $entry)
        $infoOffset = $entryOffset + 4
        $info = [BitConverter]::ToUInt32($bytes, $infoOffset)
        $relocationType = $info -band 0xff
        if ($relocationType -eq 40 -or $relocationType -eq 0) {
            if ($relocationType -eq 40) { $removedV4bx++ } else { $removedNone++ }
            continue
        }
        [Array]::Copy($bytes, $entryOffset, $bytes, $writeOffset, [int]$entrySize)
        $writeOffset += [int]$entrySize
    }
    $newSize = [uint32]($writeOffset - [int]$dataOffset)
    [Array]::Copy([BitConverter]::GetBytes($newSize), 0, $bytes, $header + 20, 4)
}
if (($removedV4bx + $removedNone + $normalizedExidx) -gt 0) {
    [System.IO.File]::WriteAllBytes($resolvedPath, $bytes)
}
Write-Output "ELF2MOD prep: removed $removedV4bx R_ARM_V4BX and $removedNone R_ARM_NONE relocation records."
Write-Output "ELF2MOD prep: normalized $normalizedExidx ARM unwind index section headers."
