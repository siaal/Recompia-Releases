$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms

function Select-Folder([string] $description) {
    $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
    $dialog.Description = $description
    $dialog.ShowNewFolderButton = $true
    try {
        if ($dialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) {
            return $null
        }
        return $dialog.SelectedPath
    }
    finally {
        $dialog.Dispose()
    }
}

$extractor = Join-Path $PSScriptRoot 'pokohex-extract.exe'
if (-not (Test-Path -LiteralPath $extractor -PathType Leaf)) {
    [System.Windows.Forms.MessageBox]::Show(
        'pokohex-extract.exe must be in the same folder as this script.',
        'Texture browser',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error
    ) | Out-Null
    exit 1
}

$gamePath = Select-Folder 'Select your game dump folder, or its romfs folder.'
if (-not $gamePath) {
    exit 0
}

$outputPath = Select-Folder 'Choose where to save the texture browser gallery.'
if (-not $outputPath) {
    exit 0
}

Write-Host 'Reading and decoding game texture pages. This may take a few minutes.'
& $extractor '--browse' $gamePath $outputPath
if ($LASTEXITCODE -ne 0) {
    [System.Windows.Forms.MessageBox]::Show(
        "Texture export failed. See the message above.`n`n$outputPath",
        'Texture browser',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error
    ) | Out-Null
    exit $LASTEXITCODE
}

Start-Process (Join-Path $outputPath 'index.html')
