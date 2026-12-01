# Makes tests\data\meeting.wav: a short spoken "meeting" (Windows' built-in voices, 16 kHz mono)
# for the Phase 4 end-to-end test: meeting -> suggested tasks -> accepted -> calendar -> alarm.
param([string]$Out = (Join-Path $PSScriptRoot 'meeting.wav'))
Add-Type -AssemblyName System.Speech
$lines = @(
    'Okay, quick sync before the weekend.',
    'Can you send the budget report to Dana by Friday?',
    'Sure. Also, I need to book the dentist appointment for Monday at ten thirty.',
    'The game last night was wild, by the way.',
    'Ha, yeah. I will update the project slides myself tomorrow morning.',
    'Great. Let us meet again next Tuesday at three p m to review everything.',
    'Sounds good. Talk soon.'
)
$s = New-Object System.Speech.Synthesis.SpeechSynthesizer
$voices = @($s.GetInstalledVoices() | Where-Object { $_.Enabled } | ForEach-Object { $_.VoiceInfo.Name })
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo 16000, ([System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen), ([System.Speech.AudioFormat.AudioChannel]::Mono)
$s.SetOutputToWaveFile($Out, $fmt)
$s.Rate = 0
$p = New-Object System.Speech.Synthesis.PromptBuilder
for ($i = 0; $i -lt $lines.Count; $i++) {
    $p.StartVoice($voices[$i % $voices.Count])   # two people taking turns, if two voices exist
    $p.AppendText($lines[$i])
    $p.EndVoice()
    $p.AppendBreak([TimeSpan]::FromMilliseconds(900))
}
$s.Speak($p)
$s.Dispose()
Write-Host "Wrote $Out ($($voices.Count) voices)"
