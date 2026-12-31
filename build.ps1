# 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
param(
	[string]$WindhawkRoot = '',
	[switch]$Install,
	[switch]$Autostart,
	[switch]$EnableLogging,
	[switch]$SkipTests,
	[switch]$VerifyOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
function Build-BundledModSource {
	param(
		[string]$EntryPath,
		[string]$IncludeRoot
	)
	$utf8NoBom = [System.Text.UTF8Encoding]::new($false)
	$included = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
	$expand = $null
	$expand = {
		param([string]$FilePath)
		$lines = [System.IO.File]::ReadAllLines($FilePath, $utf8NoBom)
		$out = New-Object System.Collections.Generic.List[string]
		foreach ($line in $lines) {
			if ($line -match '^\s*#pragma\s+once\s*$') {
				continue
			}
			# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
			$m = [regex]::Match($line, '^\s*#include\s+"((?:feature|support)/[^"]+)"\s*$')
			if ($m.Success) {
				$rel = $m.Groups[1].Value.Replace('/', '\')
				$target = Join-Path $IncludeRoot $rel
				if (-not (Test-Path -LiteralPath $target)) {
					throw "Local header not found: '$target' (included from '$FilePath')"
				}
				if ($included.Add($target)) {
					$out.Add("// --- begin $($m.Groups[1].Value) ---")
					foreach ($nested in (& $expand $target)) {
						$out.Add($nested)
					}
					$out.Add("// --- end $($m.Groups[1].Value) ---")
				}
				continue
			}
			$out.Add($line)
		}
		return ,$out
	}
	$merged = & $expand $EntryPath
	return ($merged -join "`r`n") + "`r`n"
}
function Copy-CompilerRuntimeLibs {
	param(
		[string]$CompilerDir,
		[string]$EngineMods64Dir
	)
	$libsDir = Join-Path $CompilerDir 'x86_64-w64-mingw32\bin'
	if (-not (Test-Path -LiteralPath $EngineMods64Dir)) {
		New-Item -ItemType Directory -Path $EngineMods64Dir -Force | Out-Null
	}
	$pairs = @(
		@('libc++.dll', 'libc++.whl'),
		@('libunwind.dll', 'libunwind.whl'),
		@('windhawk-mod-shim.dll', 'windhawk-mod-shim.dll')
	)
	foreach ($pair in $pairs) {
		$src = Join-Path $libsDir $pair[0]
		$dst = Join-Path $EngineMods64Dir $pair[1]
		if (-not (Test-Path -LiteralPath $src)) {
			throw "Required runtime library not found: '$src'"
		}
		if ((Test-Path -LiteralPath $dst) -and ((Get-Item -LiteralPath $dst).LastWriteTimeUtc -eq (Get-Item -LiteralPath $src).LastWriteTimeUtc)) {
			continue
		}
		Copy-Item -LiteralPath $src -Destination $dst -Force
	}
}
function Install-AutostartShortcut {
	param(
		[string]$WindhawkExe,
		[string]$WindhawkDir
	)
	if (-not ('UnicodeShellLink' -as [type])) {
		Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class UnicodeShellLink {
	[ComImport, Guid("00021401-0000-0000-C000-000000000046")]
	private class ShellLink {}
	[ComImport, InterfaceType(ComInterfaceType.InterfaceIsIUnknown), Guid("000214F9-0000-0000-C000-000000000046")]
	private interface IShellLinkW {
		void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszFile, int cchMaxPath, IntPtr pfd, uint fFlags);
		void GetIDList(out IntPtr ppidl);
		void SetIDList(IntPtr pidl);
		void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszName, int cchMaxName);
		void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string pszName);
		void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszDir, int cchMaxPath);
		void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string pszDir);
		void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszArgs, int cchMaxPath);
		void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string pszArgs);
		void GetHotkey(out short pwHotkey);
		void SetHotkey(short wHotkey);
		void GetShowCmd(out int piShowCmd);
		void SetShowCmd(int iShowCmd);
		void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszIconPath, int cchIconPath, out int piIcon);
		void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string pszIconPath, int iIcon);
		void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string pszPathRel, uint dwReserved);
		void Resolve(IntPtr hwnd, uint fFlags);
		void SetPath([MarshalAs(UnmanagedType.LPWStr)] string pszFile);
	}
	[ComImport, InterfaceType(ComInterfaceType.InterfaceIsIUnknown), Guid("0000010b-0000-0000-C000-000000000046")]
	private interface IPersistFile {
		void GetClassID(out Guid pClassID);
		[PreserveSig] int IsDirty();
		void Load([MarshalAs(UnmanagedType.LPWStr)] string pszFileName, uint dwMode);
		void Save([MarshalAs(UnmanagedType.LPWStr)] string pszFileName, [MarshalAs(UnmanagedType.Bool)] bool fRemember);
		void SaveCompleted([MarshalAs(UnmanagedType.LPWStr)] string pszFileName);
		void GetCurFile([MarshalAs(UnmanagedType.LPWStr)] out string ppszFileName);
	}
	public static void Save(string lnkPath, string targetPath, string arguments, string workDir, string description) {
		var link = (IShellLinkW)new ShellLink();
		link.SetPath(targetPath);
		link.SetArguments(arguments);
		link.SetWorkingDirectory(workDir);
		link.SetDescription(description);
		((IPersistFile)link).Save(lnkPath, true);
	}
	public static string ReadTarget(string lnkPath) {
		var link = (IShellLinkW)new ShellLink();
		((IPersistFile)link).Load(lnkPath, 0);
		var sb = new StringBuilder(1024);
		link.GetPath(sb, sb.Capacity, IntPtr.Zero, 0);
		return sb.ToString();
	}
}
'@
	}
	# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
	$startupDir = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\Startup'
	$legacyLnk = Join-Path $startupDir 'Windhawk (Windows Terminal).lnk'
	if (Test-Path -LiteralPath $legacyLnk) {
		Remove-Item -LiteralPath $legacyLnk -Force -ErrorAction SilentlyContinue
	}
	$lnkPath = Join-Path $startupDir 'Windhawk.lnk'
	[UnicodeShellLink]::Save($lnkPath, $WindhawkExe, '-tray-only', $WindhawkDir, 'Portable Windhawk')
	$verified = [UnicodeShellLink]::ReadTarget($lnkPath)
	if ($verified -ne $WindhawkExe) {
		throw "Autostart shortcut target mismatch: '$verified' != '$WindhawkExe'"
	}
	return $lnkPath
}
function Parse-ModMetadata {
	param([string]$SourcePath)
	$text = [System.IO.File]::ReadAllText($SourcePath, [System.Text.UTF8Encoding]::new($false))
	$idMatch = [regex]::Match($text, '(?m)^//\s*@id\s+(\S+)\s*$')
	$verMatch = [regex]::Match($text, '(?m)^//\s*@version\s+(\S+)\s*$')
	if (-not $idMatch.Success -or -not $verMatch.Success) {
		throw "Missing @id or @version metadata in '$SourcePath'"
	}
	$includes = @([regex]::Matches($text, '(?m)^//\s*@include\s+(.+?)\s*$') | ForEach-Object { $_.Groups[1].Value.Trim() })
	$archs = @([regex]::Matches($text, '(?m)^//\s*@architecture\s+(.+?)\s*$') | ForEach-Object { $_.Groups[1].Value.Trim() })
	return [PSCustomObject]@{
		Id           = $idMatch.Groups[1].Value.Trim()
		Version      = $verMatch.Groups[1].Value.Trim()
		Include      = $includes
		Architecture = $archs
	}
}
function Remove-LegacyModArtifacts {
	param(
		[string]$AppDataDir,
		[string]$LegacyLocalModId
	)
	$engineDir = Join-Path $AppDataDir 'Engine'
	$engineModsDir = Join-Path $engineDir 'Mods'
	$engineMods64Dir = Join-Path $engineModsDir '64'
	$modsWritableDir = Join-Path $engineDir 'ModsWritable'
	$modsSourceDir = Join-Path $AppDataDir 'ModsSource'
	$targets = @(
		(Join-Path $engineModsDir ($LegacyLocalModId + '.ini')),
		(Join-Path $modsWritableDir ($LegacyLocalModId + '.ini')),
		(Join-Path $modsSourceDir ($LegacyLocalModId + '.wh.cpp'))
	)
	foreach ($t in $targets) {
		if (Test-Path -LiteralPath $t) {
			Remove-Item -LiteralPath $t -Force -ErrorAction SilentlyContinue
		}
	}
	foreach ($oldDll in @(Get-ChildItem -LiteralPath $engineMods64Dir -Filter ($LegacyLocalModId + '_*.dll') -ErrorAction SilentlyContinue)) {
		Remove-Item -LiteralPath $oldDll.FullName -Force -ErrorAction SilentlyContinue
	}
}
function Resolve-EngineVersionDir {
	param([string]$WindhawkDir)
	$whIni = Join-Path $WindhawkDir 'windhawk.ini'
	if (-not (Test-Path -LiteralPath $whIni)) {
		throw "windhawk.ini not found under '$WindhawkDir'"
	}
	$raw = [System.IO.File]::ReadAllText($whIni)
	$m = [regex]::Match($raw, '(?m)^\s*EnginePath\s*=\s*(.+?)\s*$')
	if (-not $m.Success) {
		throw "EnginePath missing in '$whIni'"
	}
	$r = Join-Path $WindhawkDir $m.Groups[1].Value.Trim()
	if (-not (Test-Path -LiteralPath $r)) {
		throw "Resolved EnginePath does not exist: '$r'"
	}
	return $r
}
# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
function Merge-EngineIncludeProcesses {
	param(
		[string]$SettingsPath,
		[string[]]$RequiredProcesses
	)
	$entries = New-Object System.Collections.Generic.List[string]
	$seen = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
	foreach ($proc in $RequiredProcesses) {
		if ($proc -and $seen.Add($proc)) {
			$entries.Add($proc)
		}
	}
	if (Test-Path -LiteralPath $SettingsPath) {
		$raw = [System.IO.File]::ReadAllText($SettingsPath)
		$m = [regex]::Match($raw, '(?m)^\s*Include\s*=\s*(.*)$')
		if ($m.Success) {
			foreach ($item in ($m.Groups[1].Value.Trim() -split '\|')) {
				$clean = $item.Trim()
				if ($clean -and $seen.Add($clean)) {
					$entries.Add($clean)
				}
			}
		}
	}
	return ($entries -join '|')
}
function Write-UnicodeIni {
	param(
		[string]$Path,
		[string[]]$Lines
	)
	$parent = Split-Path -Parent $Path
	if (-not (Test-Path -LiteralPath $parent)) {
		New-Item -ItemType Directory -Path $parent -Force | Out-Null
	}
	$utf16LeBom = [System.Text.UnicodeEncoding]::new($false, $true)
	$content = ($Lines -join "`r`n") + "`r`n"
	[System.IO.File]::WriteAllText($Path, $content, $utf16LeBom)
}
# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
$modRoot = $PSScriptRoot
if (-not $WindhawkRoot) {
	$WindhawkRoot = 'C:\tools\Windhawk'
}
$WindhawkRoot = (Resolve-Path -LiteralPath $WindhawkRoot).Path
$compilerDir = Join-Path $WindhawkRoot 'Compiler'
$clangExe = Join-Path $compilerDir 'bin\clang++.exe'
if (-not (Test-Path -LiteralPath $clangExe)) {
	throw "Windhawk clang++.exe not found at '$clangExe'"
}
$engineDir = Resolve-EngineVersionDir -WindhawkDir $WindhawkRoot
$windhawkLib = Join-Path $engineDir '64\windhawk.lib'
if (-not (Test-Path -LiteralPath $windhawkLib)) {
	throw "windhawk.lib not found at '$windhawkLib'"
}
$srcMain = Join-Path $modRoot '⛯'
$srcTest = Join-Path $modRoot 'tests'
$modEntry = Join-Path $srcMain 'mod.wh.cpp'
$meta = Parse-ModMetadata -SourcePath $modEntry
$localModId = 'local@' + $meta.Id
$outDir = Join-Path $modRoot 'output'
$dllFileName = '{0}_{1}.dll' -f $meta.Id, $meta.Version
$outputDll = Join-Path $outDir $dllFileName
$tempWork = Join-Path ([System.IO.Path]::GetTempPath()) ('df-wt-mod-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tempWork -Force | Out-Null
try {
	$stagedMain = Join-Path $tempWork 'main'
	$stagedTest = Join-Path $tempWork 'test'
	$stagedLib = Join-Path $tempWork 'windhawk.lib'
	$stagedEntry = Join-Path $stagedMain 'mod.wh.cpp'
	$stagedBundled = Join-Path $tempWork 'bundled.wh.cpp'
	$stagedDll = Join-Path $tempWork $dllFileName
	$stagedBundledDll = Join-Path $tempWork 'bundled.dll'
	Copy-Item -LiteralPath $srcMain -Destination $stagedMain -Recurse -Force
	Copy-Item -LiteralPath $windhawkLib -Destination $stagedLib -Force
	if (-not $SkipTests) {
		Copy-Item -LiteralPath $srcTest -Destination $stagedTest -Recurse -Force
		$featureTests = @(
			'support\module_and_symbol_test.cpp',
			'feature\tab_drag_reentrancy\tab_drag_reentrancy_test.cpp',
			'feature\layout_persistence\layout_persistence_test.cpp'
		)
		foreach ($testRel in $featureTests) {
			$testSrc = Join-Path $stagedTest $testRel
			$testExe = Join-Path $tempWork ([System.IO.Path]::GetFileNameWithoutExtension($testRel) + '.exe')
			& $clangExe '-std=c++23' '-O2' '-Wall' '-Wextra' '-Werror' '-DUNICODE' '-D_UNICODE' '-DWINVER=0x0A00' '-D_WIN32_WINNT=0x0A00' ('-I' + $stagedMain) ('-I' + $stagedTest) '-target' 'x86_64-w64-mingw32' '-static' $testSrc '-luuid' '-o' $testExe
			if (0 -ne $LASTEXITCODE) {
				throw "Unit test compilation failed ($testRel) with exit code $LASTEXITCODE"
			}
			& $testExe
			if (0 -ne $LASTEXITCODE) {
				throw "Unit test execution failed ($testRel) with exit code $LASTEXITCODE"
			}
		}
	}
	$bundledSource = Build-BundledModSource -EntryPath $stagedEntry -IncludeRoot $stagedMain
	[System.IO.File]::WriteAllText($stagedBundled, $bundledSource, [System.Text.UTF8Encoding]::new($false))
	# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
	$macroQuote = if (7 -le $PSVersionTable.PSVersion.Major) { '"' } else { '\"' }
	$baseCompileArgs = @(
		'-std=c++23',
		'-O2',
		'-shared',
		'-Wall',
		'-Wextra',
		'-Werror',
		'-DUNICODE',
		'-D_UNICODE',
		'-DWINVER=0x0A00',
		'-D_WIN32_WINNT=0x0A00',
		'-D_WIN32_IE=0x0A00',
		'-DNTDDI_VERSION=0x0A000008',
		'-D__USE_MINGW_ANSI_STDIO=0',
		'-DWH_MOD',
		('-DWH_MOD_ID=L{1}{0}{1}' -f $localModId, $macroQuote),
		('-DWH_MOD_VERSION=L{1}{0}{1}' -f $meta.Version, $macroQuote),
		$stagedLib,
		'-include',
		'windhawk_api.h',
		('-ffile-prefix-map={0}=.' -f ($tempWork -replace '\\', '/')),
		'-target',
		'x86_64-w64-mingw32',
		'-Wl,--export-all-symbols',
		'-Wl,--no-insert-timestamp'
	)
	Push-Location -LiteralPath $compilerDir
	try {
		& $clangExe @baseCompileArgs ('-I' + $stagedMain) $stagedEntry '-o' $stagedDll
		if (0 -ne $LASTEXITCODE) {
			throw "Modular mod compilation failed with exit code $LASTEXITCODE"
		}
		& $clangExe @baseCompileArgs $stagedBundled '-o' $stagedBundledDll
		if (0 -ne $LASTEXITCODE) {
			throw "Bundled ModsSource compilation failed with exit code $LASTEXITCODE"
		}
	}
	finally {
		Pop-Location
	}
	$stagedHash = (Get-FileHash -LiteralPath $stagedDll -Algorithm SHA256).Hash.ToLowerInvariant()
	$stagedBytes = (Get-Item -LiteralPath $stagedDll).Length
	Write-Output "MOD_ID=$localModId"
	Write-Output "MOD_VERSION=$($meta.Version)"
	Write-Output "STAGED_DLL_SHA256=$stagedHash"
	Write-Output "STAGED_DLL_BYTES=$stagedBytes"
	Write-Output "BUNDLED_SOURCE_VERIFIED=true"
	if (-not $VerifyOnly) {
		if (-not (Test-Path -LiteralPath $outDir)) {
			New-Item -ItemType Directory -Path $outDir -Force | Out-Null
		}
		Copy-Item -LiteralPath $stagedDll -Destination $outputDll -Force
		Write-Output "BUILT_DLL=$outputDll"
		Write-Output "BUILT_SHA256=$((Get-FileHash -LiteralPath $outputDll -Algorithm SHA256).Hash.ToLowerInvariant())"
	}
	if ($Install -and -not $VerifyOnly) {
		$appDataDir = Join-Path $WindhawkRoot 'AppData'
		$engineAppDataDir = Join-Path $appDataDir 'Engine'
		$engineModsDir = Join-Path $engineAppDataDir 'Mods'
		$engineMods64Dir = Join-Path $engineModsDir '64'
		$modsSourceDir = Join-Path $appDataDir 'ModsSource'
		if (-not (Test-Path -LiteralPath $modsSourceDir)) {
			New-Item -ItemType Directory -Path $modsSourceDir -Force | Out-Null
		}
		Remove-LegacyModArtifacts -AppDataDir $appDataDir -LegacyLocalModId 'local@wt-tab-drag-reentrancy-fix'
		Copy-CompilerRuntimeLibs -CompilerDir $compilerDir -EngineMods64Dir $engineMods64Dir
		$installedDllName = '{0}_{1}_{2}.dll' -f $localModId, $meta.Version, $stagedHash.Substring(0, 8)
		$installedDllPath = Join-Path $engineMods64Dir $installedDllName
		if (-not (Test-Path -LiteralPath $installedDllPath)) {
			Copy-Item -LiteralPath $outputDll -Destination $installedDllPath -Force
		}
		Copy-Item -LiteralPath $stagedBundled -Destination (Join-Path $modsSourceDir ($localModId + '.wh.cpp')) -Force
		$logFlag = if ($EnableLogging) { '1' } else { '0' }
		$modIniPath = Join-Path $engineModsDir ($localModId + '.ini')
		Write-UnicodeIni -Path $modIniPath -Lines @(
			'[Mod]',
			('LibraryFileName=' + $installedDllName),
			'Disabled=0',
			('LoggingEnabled=' + $logFlag),
			('DebugLoggingEnabled=' + $logFlag),
			('Include=' + ($meta.Include -join '|')),
			'Exclude=',
			'IncludeCustom=',
			'ExcludeCustom=',
			'IncludeExcludeCustomOnly=0',
			'PatternsMatchCriticalSystemProcesses=0',
			('Architecture=' + ($meta.Architecture -join '|')),
			('Version=' + $meta.Version),
			'',
			'[Settings]',
			'blockExternalTerminalDragOver=0',
			'layoutPersistIntervalSeconds=1800',
			'layoutPersistDebounceMs=2000',
			'layoutPersistStartupGraceSeconds=15',
			'layoutPersistFlushToDisk=1'
		)
		Write-UnicodeIni -Path (Join-Path $appDataDir 'settings.ini') -Lines @(
			'[Settings]',
			'Language=en',
			('LoggingVerbosity=' + $logFlag),
			'HideTrayIcon=0',
			'AlwaysCompileModsLocally=1',
			'DisableUpdateCheck=1',
			'DontAutoShowToolkit=0',
			'DisableToolkitHotkey=0',
			'ModTasksDialogDelay=2000',
			'SafeMode=0'
		)
		# 2026-12-31 https://github.com/df-windows/windhawk/issues/1
		$engineSettingsPath = Join-Path $engineAppDataDir 'settings.ini'
		$mergedInclude = Merge-EngineIncludeProcesses -SettingsPath $engineSettingsPath -RequiredProcesses $meta.Include
		Write-UnicodeIni -Path $engineSettingsPath -Lines @(
			'[Settings]',
			('LoggingVerbosity=' + $logFlag),
			('Include=' + $mergedInclude),
			'Exclude=*',
			'ThreadAttachExempt=',
			'InjectIntoCriticalProcesses=0',
			'InjectIntoIncompatiblePrograms=0',
			'InjectIntoGames=0'
		)
		foreach ($oldDll in @(Get-ChildItem -LiteralPath $engineMods64Dir -Filter ($localModId + '_*.dll') -ErrorAction SilentlyContinue)) {
			if ($oldDll.Name -ne $installedDllName) {
				Remove-Item -LiteralPath $oldDll.FullName -Force -ErrorAction SilentlyContinue
			}
		}
		$windhawkExe = Join-Path $WindhawkRoot 'windhawk.exe'
		Write-Output "INSTALLED_DLL=$installedDllPath"
		Write-Output "INSTALLED_INI=$modIniPath"
		Write-Output "WINDHAWK_EXE=$windhawkExe"
		if ($Autostart) {
			$lnk = Install-AutostartShortcut -WindhawkExe $windhawkExe -WindhawkDir $WindhawkRoot
			Write-Output "AUTOSTART_SHORTCUT=$lnk"
		}
	}
}
finally {
	if (Test-Path -LiteralPath $tempWork) {
		Remove-Item -LiteralPath $tempWork -Recurse -Force -ErrorAction SilentlyContinue
	}
}
