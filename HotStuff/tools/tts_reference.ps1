# Speak sentences with the Windows voice and log each phoneme's time: a reference to copy.
# tts_reference.ps1 <outdir> [voice]   reads <outdir>\sentences.txt ("name|text" per line)
param([string]$out, [string]$voice = "Microsoft Zira Desktop")
Add-Type -AssemblyName System.Speech
$lines = Get-Content "$out\sentences.txt" -Encoding UTF8
foreach ($l in $lines) {
  $parts = $l.Split("|"); $name = $parts[0]; $text = $parts[1]
  $s = New-Object System.Speech.Synthesis.SpeechSynthesizer
  $s.SelectVoice($voice)
  $s.Rate = -1
  $fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)
  $s.SetOutputToWaveFile("$out\$name.wav", $fmt)
  $rows = New-Object System.Collections.ArrayList
  $h = Register-ObjectEvent -InputObject $s -EventName PhonemeReached -Action {
    [void]$Event.MessageData.Add(("{0}`t{1}`t{2}" -f $EventArgs.AudioPosition.TotalMilliseconds, $EventArgs.Duration.TotalMilliseconds, [int][char]$EventArgs.Phoneme[0]))
  } -MessageData $rows
  $s.Speak($text)
  Start-Sleep -Milliseconds 300
  Unregister-Event -SourceIdentifier $h.Name
  $s.SetOutputToNull(); $s.Dispose()
  [System.IO.File]::WriteAllLines("$out\$name.txt", [string[]]$rows, (New-Object System.Text.UTF8Encoding($false)))
  "$name $($rows.Count) phonemes"
}
