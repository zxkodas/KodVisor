# Downloads a list of files into a folder, and checks each one. The scripts get-linux.ps1 and
# get-pc.ps1 use it. Each file has a Name, where it's From, and its Hash.
# Files that are already there are kept.
param($folder, $files)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue' # the progress bar makes downloads much slower
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'

New-Item -ItemType Directory -Force $folder | Out-Null
foreach ($file in $files) {
    $path = Join-Path $folder $file.Name
    if (-not (Test-Path $path)) {
        # The user agent tells the server which program asks. SourceForge sends a web page to
        # browsers and the file itself to download tools like Wget, so we say we are one.
        Invoke-WebRequest $file.From -OutFile "$path.new" -UseBasicParsing -UserAgent 'Wget'
        # The hash is like a fingerprint of the file. If one byte changes, the hash changes too.
        $hash = (Get-FileHash "$path.new" -Algorithm SHA256).Hash
        if ($hash -ne $file.Hash) {
            Remove-Item "$path.new"
            throw "$($file.Name) is not the file we expected. Its hash is $hash."
        }
        Move-Item "$path.new" $path
    }
    Write-Host "ok      $($file.Name)"
}
