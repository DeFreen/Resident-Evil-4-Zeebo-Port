param([Parameter(Mandatory=$true)][string]$ElfPath)
$ErrorActionPreference = 'Stop'
$targetPath = [System.IO.Path]::GetFullPath($ElfPath)
$data = [System.IO.File]::ReadAllBytes($targetPath)
if ($data.Length -lt 52 -or $data[0] -ne 127 -or $data[1] -ne 69 -or $data[2] -ne 76 -or $data[3] -ne 70 -or $data[4] -ne 1 -or $data[5] -ne 1 -or [BitConverter]::ToUInt16($data,18) -ne 40) {
    throw 'Expected ARM ELF32 little endian.'
}
$tableOffset = [BitConverter]::ToUInt32($data,32)
$tableStride = [BitConverter]::ToUInt16($data,46)
$tableCount = [BitConverter]::ToUInt16($data,48)
if ($tableStride -lt 40 -or [long]$tableOffset + [long]$tableStride * $tableCount -gt $data.Length) {
    throw 'Invalid section table.'
}
function Put-Word([int]$at,[uint32]$value) {
    [Array]::Copy([BitConverter]::GetBytes($value),0,$data,$at,4)
}
$groups = 0
for ($index=0; $index -lt $tableCount; $index++) {
    $at = $tableOffset + $index * $tableStride
    $kind = [BitConverter]::ToUInt32($data,$at+4)
    $flags = [BitConverter]::ToUInt32($data,$at+8)
    if ($kind -eq 17) {
        # Partial link already selected the module's template definitions.
        # Remove only their grouping metadata; retain all code and relocations.
        Put-Word $at 0
        Put-Word ($at+4) 0
        Put-Word ($at+20) 0
        Put-Word ($at+24) 0
        Put-Word ($at+28) 0
        $groups++
    }
    if (($flags -band 512) -ne 0) { Put-Word ($at+8) ($flags-512) }
}
[System.IO.File]::WriteAllBytes($targetPath,$data)
Write-Output ('Resident COMDAT groups: ' + $groups)
