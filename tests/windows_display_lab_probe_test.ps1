#requires -Version 5.1
# Parser and synthetic BCD fixtures only: does not run the live Windows probe.
$ErrorActionPreference = 'Stop'
$probe = Join-Path (Split-Path -Parent $PSScriptRoot) 'packaging/windows/DisplayLabProbe.ps1'
$tokens = $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($probe, [ref]$tokens, [ref]$errors)
if ($errors.Count -ne 0) { throw ('Probe parse failure: ' + ($errors.Message -join '; ')) }
$helper = $ast.Find({
    param($node)
    $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Read-BootFlag'
}, $true)
if ($null -eq $helper) { throw 'Read-BootFlag missing.' }
# The fixture executes the single pure parser helper without touching Windows.
. ([scriptblock]::Create($helper.Extent.Text))
$sample = @'
Windows Boot Loader
-------------------
identifier              {current}
testsigning             YeS
nointegritychecks       No
'@
if ((Read-BootFlag $sample 'testsigning') -cne 'enabled') { throw 'Expected enabled.' }
if ((Read-BootFlag $sample 'nointegritychecks') -cne 'disabled') { throw 'Expected disabled.' }
if ((Read-BootFlag 'notestsigning Yes' 'testsigning') -cne 'not-listed') { throw 'Unexpected partial match.' }
if ((Read-BootFlag 'testsigning Oui' 'testsigning') -cne 'unknown') { throw 'Localized state must remain unknown.' }
Write-Output 'Display probe syntax and synthetic boot-state checks passed.'
