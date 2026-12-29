# Wysyla gotowy strumien (.prn) do drukarki bez udzialu jej sterownika (RAW).
# Uzycie:  .\drukuj-raw.ps1 -Drukarka "nazwa z listy drukarek" [-Plik sp112-test.prn]
param([Parameter(Mandatory)][string]$Drukarka, [string]$Plik = "$PSScriptRoot\sp112-test.prn")
$ErrorActionPreference = 'Stop'
if (-not (Get-Printer -Name $Drukarka -ErrorAction SilentlyContinue)) { throw "Nie ma drukarki '$Drukarka'" }
Add-Type -TypeDefinition @"
using System; using System.ComponentModel; using System.Runtime.InteropServices;
public static class RawDruk {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] struct DOC { public string Name, Output, Type; }
  [DllImport("winspool.drv", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool OpenPrinterW(string n, out IntPtr h, IntPtr d);
  [DllImport("winspool.drv", CharSet=CharSet.Unicode, SetLastError=true)] static extern int StartDocPrinterW(IntPtr h, int l, ref DOC d);
  [DllImport("winspool.drv", SetLastError=true)] static extern bool StartPagePrinter(IntPtr h);
  [DllImport("winspool.drv", SetLastError=true)] static extern bool WritePrinter(IntPtr h, byte[] b, int n, out int w);
  [DllImport("winspool.drv", SetLastError=true)] static extern bool EndPagePrinter(IntPtr h);
  [DllImport("winspool.drv", SetLastError=true)] static extern bool EndDocPrinter(IntPtr h);
  [DllImport("winspool.drv", SetLastError=true)] static extern bool ClosePrinter(IntPtr h);
  static void Ok(bool r) { if (!r) throw new Win32Exception(Marshal.GetLastWin32Error()); }
  public static int Wyslij(string drukarka, byte[] dane) {
    IntPtr h; int w; Ok(OpenPrinterW(drukarka, out h, IntPtr.Zero));
    try {
      var d = new DOC { Name = "SP 112 test", Type = "RAW" };
      Ok(StartDocPrinterW(h, 1, ref d) != 0);
      try { Ok(StartPagePrinter(h)); Ok(WritePrinter(h, dane, dane.Length, out w)); Ok(EndPagePrinter(h)); } finally { EndDocPrinter(h); }
      if (w != dane.Length) throw new Exception("Wyslano tylko " + w + " z " + dane.Length);
      return w;
    } finally { ClosePrinter(h); }
  }
}
"@
$b = [IO.File]::ReadAllBytes((Resolve-Path $Plik))
"Wyslano $([RawDruk]::Wyslij($Drukarka, $b)) bajtow do '$Drukarka'."
