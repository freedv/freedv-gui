# Introduction

FreeDV GUI (or just FreeDV) is a GUI program for Linux, Windows, and
macOS for running FreeDV on a desktop PC or laptop.

This is a live document.  Notes on new FreeDV features are being added as they are developed. 

# Getting Started

This section contains instructions to help you get started.

## System Requirements

FreeDV is officially supported on the following operating systems and versions:

* Windows: Windows 10 and later
* macOS: macOS Big Sur (11.0) and later (ARM and Intel)
* Linux: Ubuntu 22.04 LTS and later, Fedora 42 and later

While it may be possible to execute FreeDV on additional platforms and distributions 
(especially ones similar to ones currently supported), this is not guaranteed. Any 
bugfixes required for an unsupported platform may be deferred or rejected, especially 
if there is impact to supported platforms. Requests for official support of new platforms 
should go through our existing [Feature Request process](https://github.com/freedv/freedv-gui/issues/new?template=feature_request.yml).

## Setup Wizard

Upon starting FreeDV for the first time, the Setup Wizard dialog will appear. This
is a streamlined setup process for FreeDV optimized for hardware commonly used
by amateur radio operators and is divided into four sections:

1. CAT/PTT control,
2. Receive audio,
3. Transmit audio, and
4. Reporting.

Note that you can always return to this dialog by going to *Settings->Setup Wizard*.

### CAT/PTT control

Setup Wizard supports three methods of radio control:

1. No radio control (e.g. using a VOX audio device such as SignaLink),
2. Hamlib, OmniRig or TCI CAT control, and
3. Serial port PTT control.

Simply select the option that matches your radio setup and the required fields will
appear. For Hamlib, these are typically the type of radio you're using as well as the
serial port it's connected to (or TCP/IP hostname:port). Serial port PTT control requires 
the serial port your radio is using as well as whether your radio's PTT is triggered
via the RTS or DTR pin (and the required polarity for either). TCI needs the host and
port of your SDR software's TCI server, and which of its transceivers to control (see
[TCI](#tci) below).

### Sound Card Configuration

To configure your sound card(s) using the Setup Wizard, simply select the sound device(s)
associated with your radio and the microphone and speaker devices you wish to use
to hear decoded audio as well as to transmit audio. If you're setting up a receive-only
station, you can check "Receive only" when prompted.

### Reporting

While not required, it is recommended to enable reporting so that others
can see who is currently receiving them. This also allows the FreeDV
application to control the radio's frequency and mode. Both sides of a contact 
must have this enabled in order for contacts to be reported. To configure 
reporting, simply enable the feature here and enter your callsign and current 
grid square/locator.

Reporting accepts amateur radio callsigns only (e.g. W1AW, 2E0ABC or 3DA0RU), 
so FreeDV won't save a callsign in any other format; the box turns red when it 
won't be saved. If FreeDV Reporter's server doesn't accept the callsign FreeDV has, 
FreeDV says so, and the FreeDV Reporter window shows the other stations without 
reporting yours.

For more information about the reporting feature, see the "FreeDV Reporting" section below.

## Advanced Setup

### Sound Card Configuration

#### Receive Only (One Sound Card)

For this setup, you just need the basic sound hardware in your computer, 
for example a microphone/speaker on your computer.

1. Open the *Setings - Edit Settings* Dialog
1. At the bottom select *RX Audio* Tab
1. In *Input To Computer From Radio* select your default sound input device (usually at the top)
1. In the *Output From Computer To Speaker/Headphones* window select your default sound output device (usually at the top)
1. At the bottom select *TX Audio* Tab
1. Check "Receive only"
1. Press OK to close the dialog

When you press Start FreeDV will start decoding any incoming signals
on the microphone input, playing the decoded audio out of your
speaker.  If no valid FreeDV signals are received, no audio will be
played.

If you connect the microphone input on your computer to your radio
receiver, you can decode off air signals.  If you have a rig
interface, try configuring that as the *From Radio To Computer*
device, with your computer's sound card as the *From Computer To
Speaker/Headphone* device.

If you don't have anyone to transmit FreeDV signals to you, try the
test wave files in the next section.

#### Transmit/Receive (Two Sound Cards)

For TX/RX operation you need to configure two sound cards, by setting
up Tools - Audio Config *Transmit* and *Receive* Tabs.

When receiving, FreeDV off-air signals **from** your radio are decoded
by your computer and sent **to** your speaker/headphones, where you
can listen to them.

When transmitting, FreeDV takes your voice **from** the microphone,
and encodes it to a FreeDV signal in you computer which is sent **to**
your radio for transmission over the air.

Tab | Sound Device | Notes
--------------- | ---------------------------------------------- | ----------------------------------------------
Receive Tab | Input To Computer From Radio | The off air FreeDV signal **from** your radio rig interface to your computer
Receive Tab | Output From Computer To Speaker/Headphones | The decoded audio from your computer to your Speaker/Headphones
Transmit Tab | Input From Microphone To Computer | Your voice from the microphone to your computer
Transmit Tab | Output From Computer To Radio | The FreeDV signal from your computer sent **to** your rig interface for TX

#### Changing Audio Devices

If you change audio devices (e.g. add or remove sound cards, USB hardware), it's a good idea to check the Tools/Audio Config dialog before pressing **Start**, to verify the audio devices are as expected. This is particularly important if any audio devices e.g. Headsets, USB Sound Cards, or Virtual Cables have been disconnected since the last time FreeDV was used.

Hitting **Refresh** in the lower left hand corner of the Tools/Audio Config will normally update the audio devices list. Keeping a screen shot of a known working configuration will be useful for new users. Unexpected audio configuration changes may also occur following a Windows updates.

Another solution is to re-start FreeDV and check Tools/Audio Config again after changing any audio hardware.

#### Devices Moved by the Sound Server (Linux)

On Linux, the sound server (PipeWire or PulseAudio) can move FreeDV's audio to another device while FreeDV is running. It does this when a device is unplugged or stops working, including when a USB device can't start because there isn't enough USB bandwidth available. You can also move FreeDV's audio yourself with an audio mixer such as pavucontrol. FreeDV follows these moves and saves the new devices in its settings, so it'll use them the next time it starts. When this happens, FreeDV shows which of its audio streams were moved and to which devices.

If you didn't request the move, select the correct devices again in Tools/Audio Config. If moves keep happening with USB audio devices, see [Several USB Audio Devices on One Hub](#several-usb-audio-devices-on-one-hub) below.

#### Several USB Audio Devices on One Hub

If your radio's built-in sound card and other USB audio devices (e.g. a USB headset, microphone or speakers) are plugged into the same USB hub, there may not be enough USB bandwidth for all of them at once. Many hubs share one 12 Mbit/s link among all of the older "full speed" devices plugged into them, and FreeDV can have up to four audio streams open at the same time. When there isn't enough bandwidth, a device fails to start or stops partway through:

* On Windows, FreeDV reports an audio error, for example error -2004287484 (the device is no longer available).
* On Linux, the sound server moves FreeDV's audio to another device (see above). Messages containing "Not enough bandwidth" in the output of `sudo dmesg` confirm the cause.

Plugging your radio directly into the computer, with the other audio devices on a different port, normally fixes it. A hub with a transaction translator for each port (often described as "multi-TT") also helps.

### CAT/PTT Configuration

The Tools->CAT and PTT Config dialog supports three different ways to control PTT on
your radio:

+ VOX: sends a tone to the left channel of the Transmit/To Radio sound card
+ Hamlib: support for many different radios via the Hamlib library and a serial port (or via TCP/IP for some devices, e.g. SDRs or FLrig/rigctld).
+ Serial Port: direct access to the serial port pins
+ OmniRig (Windows only): control via the OmniRig COM server
+ TCI: control via the TCI (Transceiver Control Interface) server built into SDR software such as ExpertSDR, Thetis or AetherSDR (see [TCI](#tci) below)

You may also optionally configure an additional serial port for PTT input.
This can be useful for interfacing devices like foot switches to 
FreeDV. If configured, FreeDV will switch into transmit mode (including
sending the needed Hamlib or serial commands to initiate PTT) when it
detects the configured signal.

Once you have configured PTT, try the **Test** button.

Serial PTT support is complex.  We get many reports that FreeDV
PTT doesn't work on a particular radio, but may work fine with other
programs such as Fldigi.  This is often a mismatch between the serial
parameters Hamlib is using with FreeDV and your radio. For example you
may have changed the default serial rate on your radio. Carefully
check the serial parameters on your radio match those used by FreeDV
in the PTT Dialog.

Also see [Common Problems](#common-problems) section of this manual.

#### Hamlib

Hamlib comes with a default serial rate for each radio.  If your radio
has a different serial rate change the Serial Rate drop down box to
match your radio.

Hamlib also chooses how the serial port's flow control is handled, which
for some radios means waiting for a CTS line that never comes: USB to
serial interfaces often carry only the TX, RX and ground wires.  If FreeDV
times out while connecting to a radio that works with other programs,
change the Serial Handshake drop down box to "None".  "Default" leaves
whatever Hamlib has for the radio in place.  Importing settings from WSJT-X
(or WS, JTDX or JS8Call) in the Setup Wizard brings its handshake setting
across too.  With "None" or "XONXOFF", FreeDV also turns the serial port's
RTS line off, as some radios transmit while it's on; check "Force RTS"
if your interface needs it (for example, to power it).

When **Test** is pressed, the "Serial Params" field is populated and
displayed.  This will help track down any mismatches between Hamlib
and your radio.

If you are really stuck, download Hamlib and test your radio's PTT
using the command line ```rigctl``` program.

#### TCI

TCI is a network protocol (running over a WebSocket) that SDR software such as
ExpertSDR (SunSDR), Thetis (Apache Labs/Hermes Lite), AetherSDR (FlexRadio) and
others, as well as servers for conventional radios, provide for control by other
programs. To use it, enable the TCI server in your SDR software, then check "Enable
CAT control via TCI" on the Radio tab of Settings->Edit Settings (or on the Setup
Wizard's CAT/PTT page) and enter:

+ Host: the name or IP address of the computer running the SDR software (`localhost`
  if it's the same computer as FreeDV),
+ Port: the port the TCI server listens on (40001 by default in ExpertSDR, 50001 in
  AetherSDR), and
+ Transceiver: which of the server's transceivers (receivers) FreeDV controls; "1" is
  the first.

Click *Test Connection* to check the host and port. FreeDV then connects to the TCI
server, without transmitting, and shows which radio it's for and how many transceivers
it has; only those can then be chosen. *Test PTT* (Settings only) keys the radio.

FreeDV then uses TCI to key the radio as well as to follow and change its frequency
and mode, as it does with Hamlib (see Settings->Edit Settings->Rig Control). TCI can
be combined with serial port PTT, in which case the serial port keys the radio and TCI
only follows and changes its frequency and mode.

The radio's audio can be exchanged over TCI as well, in place of sound devices (or
the virtual audio devices that come with your SDR software): once TCI is enabled, a
sound device named "TCI" can be chosen as the *Input To Computer From Radio* device
(RX Audio tab) and the *Output From Computer To Radio* device (TX Audio tab). In the
Setup Wizard, it's offered on the audio pages once TCI is checked on the CAT/PTT page,
which comes before them. It's the audio of the transceiver chosen above,
in mono at 48 kHz. When TCI is the To Radio device, FreeDV keys the radio with TCI as
the source of the audio to transmit, so TCI has to key the radio (not serial port PTT)
for that audio to be transmitted.

#### Icom Radio Configuration 

If using an Icom radio, Hamlib will use the radio's default CI-V address
when connecting. If this has been changed, you can specify the correct
address in the "Radio Address" field (valid values are 00 through FF
in hexadecimal). 

Note that "00" is the "wildcard" CI-V address. Your radio must have the 
"CI-V Transceive" option enabled in order for it to respond to commands
to that address. Otherwise, FreeDV must be configured to use the same
CI-V address as configured in the radio. For best results, ensure that
there are no other Icom/CI-V capable devices in the chain if 
"00"/"CI-V Transceive" is used.

#### Changing COM Port On Windows

If you change the COM port of a USB-Serial device in Device Manager,
please unplug and plug back in the USB device.  Windows/FreeDV won't
recognize the device on the new COM Port until it has been
unplugged/plugged.

## Test Wave Files

In the installation are audio files containing off-air FreeDV modem signals. 
There is one file per FreeDV mode and are in the following locations depending 
on platform:

| Platform | Typical Location                                             |
|----------|--------------------------------------------------------------|
| Windows  | C:\\Program Files\\FreeDV [version]\\share\\freedv-gui\\wav  |
| Linux    | /usr/share/freedv-gui/wav or /usr/local/share/freedv-gui/wav |
| macOS    | See https://github.com/freedv/freedv-gui/tree/master/wav    |

To play these files, first select a FreeDV mode and press Start.  Then 
choose a file using "Tools - Start/Stop Play File From Radio".  You should 
then hear decoded FreeDV speech.

These files will give you a feel for what FreeDV signals sound like,
and for the basic operation of the FreeDV software.

## Sound Card Levels

Sound card levels are generally adjusted in the computer's Control
Panel or Settings, or in some cases via controls on your rig interface
hardware or menus on your radio. In-app adjustments can also be done
using the **TX Attenuation** control on the right-hand side of the main
window. The `<<` and `>>` buttons adjust by 1.0 dB and the `<` and `>`
buttons adjust by 0.2 dB; the mouse scroll wheel can also be used to 
generate 0.2dB steps whilst hovering anywhere over the TX Attenuation
control area. Values below 0 dB attenuate the transmit signal.

When FreeDV is running, you can observe the sound card signals in the
main window tabs (From Radio, From Mic, To Mod, To Speaker).

1. On receive, FreeDV is not very sensitive to the **From Radio**
level, adjust so that the Level meter is around 75% scale and not clipping.  FreeDV uses phase
shift keying (PSK) so is not sensitive to amplitude.

1. The transmit level from your computer to your radio is important.
On transmit, adjust your level so that the ALC is **just** being
nudged.  More **is not better** with the FreeDV transmit signal.
Overdriving your transmitter will lead to a distorted transmit signal, and
a poor SNR at the receiver.  This is a very common problem.

   Right-clicking on the **TX Attenuation** control top row opens a context menu
   with the following options for the currently active amateur band:

   * **Enable auto-save of TX atten for [band]** — saves the current level for
     that band and enables automatic saving whenever the band is left or the
     program is closed. The menu item changes to **Disable auto-save of TX atten
     for [band]** once enabled, which removes the saved value and stops auto-saving.
   * **Restore TX atten level for [band]** — reverts the attenuation to the last
     auto-saved value for that band, useful for recovering a known good level
     after experimenting during a session.
    
   The **Control** panel (right-hand side) contains a **Tune** button which outputs a continuous 1500 Hz carrier for antenna matching, netting etc.
   While Tune is active the TX Attenuation controls adjust the tune signal level rather than the normal transmit level.

   Right-clicking the Tune button opens a context menu with the following options:
   * **Set tune output to minimum (-30 dB)** — immediately sets the tune attenuation to its lowest output level without transmitting, useful for safe low-power antenna tuner testing.
   * Per-band **Enable/Disable auto-save** and **Restore** options, similar to those described above for TX attenuation (shown only when a band is known).
   
   FreeDV will automatically detect band changes (via Hamlib, OmniRig or TCI CAT, or manual
   frequency entry) and load any saved attenuation value for the new band.
   When a band is left the current values for that band are saved immediately.
   
1. RADE can drive your transmitter at an average power of 45 to 55% of its peak power rating.  For example 45W RMS for a 100W PEP radio. Make sure your transmitter can handle continuous power output at these levels, and reduce the power if necessary. More information can be found in the "Operator Tips" section of the [RADE introduction document](https://github.com/drowe67/radae/blob/main/doc/rade_intro_waveform.pdf).

1. Adjust the microphone audio using your operating system's volume settings so the peaks are not clipping, 
and the average is about 75% of max scale on the Level meter. If additional adjustments are needed, the "Mic Level"
slider on the right hand side of the main window will allow you to adjust audio levels +/- 20 dB. The "From Mic" tab 
will show audio after Mic Level adjustments, but before AGC (if enabled). If additional adjustments are performed,
the peaks in this plot should not exceed approximately +/- 0.5.  

1. AGC is enabled by default and is recommended that it remain on. If desired, it can be disabled by going to Tools->Filters.
The "To Mod" plot shows the audio that will ultimately be transmitted out over the air, after AGC (if enabled) processing.

## Audio Processing

FreeDV likes a clean path through your radio.  Turn all audio
processing **OFF** on transmit and receive:

+ On receive, DSP noise reduction should be off.

+ On transmit, speech compression should be off.

+ Keep the receive audio path as "flat" as possible, no special filters.

+ FreeDV will not work any better if you band pass filter the off air
received signals.  It has its own, very tight filters in the
demodulator.

## USB or LSB?

FreeDV has standardized on upper sideband for RADE, regardless of the location in the band. As an aid to this, FreeDV will show the current mode on the bottom of the window upon pressing the Start button if Hamlib is enabled and your radio supports retrieving frequency and mode information over CAT. If your radio is using an unexpected mode, it will display that mode on the bottom of the window next to the Clear button in red letters. When a session is not active, Hamlib isn't enabled, or if your radio doesn't support retrieving frequency and mode over CAT, it will remain grayed out with "unk" displaying instead of the mode (for "unknown").

Note that if in Analog mode, FreeDV will use the appropriate sideband for the band.  To ensure that the same portion of spectrum is used by both digital and analog modes FreeDV will adjust the radio frequency by +3kHz on the legacy LSB bands. i.e. 40, 80 and 160 meters. (For example, 7177 kHz becomes 7180 kHz when the Analog button is pushed.)

### Dial or Center Frequency

By default FreeDV shows frequencies as your radio's USB dial reading. As RADEV2 is always on USB, its signal is centered
1.5kHz above the dial, and some operators prefer to see that center frequency instead. To do this, select "Center" for
"Show frequencies as" in Settings->Edit Settings->Rig Control. With "Center" selected:

* The frequency box in the main window is labeled "Center Freq." and shows and accepts center frequencies (e.g. 14.2375
  for a dial of 14.2360). Hovering over it shows the matching dial frequency and the radio's mode, e.g. "14.2360MHz USB
  dial" (or "LSB" if the radio is on the wrong sideband). Hovering over a frequency in its drop-down list shows that
  frequency's USB dial in the same way.
* The Predefined Frequencies list in Settings->Edit Settings->Rig Control shows and accepts center frequencies.
* The waterfall and spectrum plots are labeled relative to the center of the signal (0 at the center, 1.5kHz above the dial).
* The frequency column in the Tools->FreeDV Reporter window is titled "Ctr MHz" (or "Ctr kHz") and shows each station's
  center frequency. Filters on it take center frequencies.

Hovering over a station's frequency in the FreeDV Reporter window shows the sideband it reports (e.g. "USB"), and with
"Center" selected its dial frequency too (e.g. "14.2360MHz USB dial"). On Linux this is shown even when the FreeDV
Reporter window isn't the active one.

Only the display changes. The frequency sent to the radio, reported to FreeDV Reporter and PSK Reporter, written to
the log and saved in the configuration is still the dial frequency, so stations using either setting see each other on
the same frequencies, and the FreeDV Reporter website continues to show dial frequencies. In Analog mode FreeDV always
shows the dial frequency.

## Transceiver Filters

For most FreeDV use, your radio's receive and transmit filters should be set to the widest possible (typically around 3 kHz). 
This allows easy switching between analog mode as well as the various FreeDV modes. There has not been any testing done to
definitively confirm whether narrower bandwidths help with reception of FreeDV. Additionally, FreeDV already performs its own 
transmit filtering, so using additional narrow filtering on the radio will likely have little benefit (again, untested).

# Voice Keyer

The Voice Keyer Button on the front page puts FreeDV and your radio into 
transmit, reads a wave file of your voice to call CQ, and then switches to 
receive to see if anyone is replying.  If you press the space bar or click
the XMIT button, the voice keyer stops.  If a signal with a valid sync is 
received for a few seconds the voice keyer also stops.

The Audio tab inside Settings-Edit Settings can be used to select the wave file, set 
the RX delay, and number of times the TX/RX cycle repeats.

Additional options are also available if you right-click on the Voice Keyer button:

* "Use another voice keyer file": Allows you to trigger the voice keyer using a different file from the one configured in Settings->Edit Settings.
* "Record new voice keyer file": Triggers transmit and records your microphone audio to a file that you select. Pushing the Voice Keyer button will stop recording.
* "Monitor transmitted audio": Allows monitoring of audio while transmitting the voice keyer file. If enabled, a checkmark will appear next to this option.

# Monitoring TX Audio

FreeDV has the ability to monitor transmit audio. This can be useful for adjusting 
microphone filters when your radio is plugged into a dummy load. To enable this,
right-click on the XMIT button and choose "Monitor transmitted audio". A checkmark
will appear next to this menu option when enabled.

# Quick Record

To quickly record incoming signals from the radio, a 'Record' button is provided
in the main window. Clicking this button opens a dialog that lets you choose what
to record:

* "Off Air": records the raw audio coming in from the radio (while transmitting,
  the modulated audio being sent to the radio instead). Files are named
  "FDV_FromRadio" followed by the current date and time, plus an optional suffix.
* "Decoded": records the decoded audio coming out of the demodulator. Files are
  named "FDV_FromDecoder" in the same way. Decoded recordings can optionally be
  saved as MP3.
* "Both": records both of the above at the same time to two separate files, both
  as 16-bit 48 kHz WAV. Note that the decoded recording only starts once the
  modem syncs, and lags the off-air recording by the modem's processing delay,
  so the two files can be aligned in an audio editor. While transmitting in
  half-duplex mode the decoded recording is silent (or contains the monitored
  microphone audio if "Monitor transmitted audio" is enabled).

Clicking 'Record' again will stop recording (all active files if "Both" was
chosen).

All recordings are 16-bit, 48 kHz, mono.

The Audio tab inside Settings-Edit Settings allows control of where these recordings are
saved. By default, this is inside the current user's Documents folder.

# Multiple Configurations

By default, FreeDV uses the following locations to store configuration:

* Linux: $XDG_CONFIG_HOME/freedv/freedv.conf (see below)
* macOS: ~/Library/Preferences/FreeDV\ Preferences
* Windows: Registry (HKEY\_CURRENT\_USER\\SOFTWARE\\freedv)

On Linux, XDG_CONFIG_HOME defaults to ~/.config if not explicitly overridden. Note that 
if you are not running the AppImage, the behavior is different if your distro does not 
include wxWidgets 3.3 or newer. In those cases, the default configuration file location
is ~/.freedv, which is the same as in prior versions of FreeDV.

If you'd like to store the configuration in another location (or store multiple configurations),
FreeDV accepts the -f (or --config) command line arguments to provide an alternate location. An
absolute path is recommended here; however, if only a relative path is provided, it will be relative
to the following locations:

* Linux: ~/
* macOS: ~/Library/Preferences/
* Windows: C:\\Users\\[username]\\AppData\\Roaming

You can also save and restore different configuration files by using the Tools->Export Configuration
and Use Configuration menu items. These menu options allow for switching of configurations without
restarting FreeDV. Note that restoring a configuration file does not modify the default configuration.
However, the last restored configuration file will be loaded the next time FreeDV starts, unless you
choose Tools->Load Default Configuration or restore a different configuration file.

## Executing FreeDV With a Different Configuration (Windows)

On Windows, you can create shortcuts to FreeDV with different file names for the "-f" command line
option as described above. To create a shortcut, right-click on the Desktop or in File Explorer and 
choose New->Shortcut. Click on Browse and navigate to one of the following paths:

* C:\\Program Files\\FreeDV [version]\\bin\\freedv.exe
* C:\\Program Files (x86)\\FreeDV [version]\\bin\\freedv.exe (if the 32 bit version is installed on a 64 bit machine)

Click Next and give the shortcut a unique description (e.g. "FreeDV IC-7300"). Then push Finish to create the shortcut.

Once the shortcut has been created, right-click it and choose Properties. Find the Shortcut tab in the resulting dialog
box and add "-f" followed by the desired filename to the end of the text in the Target field. Do not add any other
quote marks.

For example, to use a file called IC7300.conf stored in the Hamradio directory on the C drive the Target field should 
appear as follows:

"C:\\Program Files\\FreeDV [version]\\bin\\freedv.exe" -f C:\\Hamradio\\IC7300.conf

# FreeDV Reporting

FreeDV has the ability to send FreeDV signal reports to various online spotting services
by enabling the option in Settings-Edit Settings (in the Reporting tab) and specifying your callsign 
and Maidenhead grid square. When enabled, this causes FreeDV to disable the free form **Txt Msg** 
field and only transmit the **Callsign** field. As this uses a different encoding format 
from the free-form text field, both sides of the contact must have this enabled for the 
contact to be reported.

FreeDV validates the received information before submitting a position report. This 
is to ensure that FreeDV does not report invalid callsigns to the service (e.g. ones that don't exist 
or that correspond to real non-FreeDV users). However, if the reporting function is disabled,
all received text will display in the main window even if it has errors.

The following services are currently supported and can be individually enabled or disabled
along with the reporting feature as a whole:

* [PSK Reporter](https://pskreporter.info/) (using the "FREEDV" mode)
* [FreeDV Reporter](https://qso.freedv.org/) -- also accessible via the Tools->FreeDV Reporter menu option.

The frequency that FreeDV reports is set by changing the "Report Frequency" drop down box in the main window. This 
is either in kilohertz (kHz) or megahertz (MHz) (configurable by going to Settings->Edit Settings->Rig Control and checking
or unchecking "Frequency entry in kHz") and will turn red if the entered value is invalid. If Hamlib support is 
also enabled, this frequency will automatically remain in sync with the current VFO on the radio (i.e. if the 
frequency is changed in the application, the radio will also change its frequency). Double-clicking on users in 
the Tools->FreeDV Reporter window will also cause this frequency to change to match the other user.

With Hamlib, OmniRig or TCI enabled (and "Manual Frequency Reporting" turned off), FreeDV also reports which sideband 
(USB or LSB) the radio is on. Other stations' sidebands, where their versions of FreeDV report them, are shown when
hovering over their frequencies in the Tools->FreeDV Reporter window (e.g. "USB") and on the FreeDV
Reporter website.
Double-clicking a station that reports its sideband, or accepting its QSY request, also puts the radio on that 
sideband (in the radio's data mode, e.g. LSB-D, unless "Use USB instead of DIGU" is checked in Settings) for as long as
FreeDV stays on that frequency, even if that isn't the sideband usually used on that band (e.g. LSB on 20 meters). A QSY
request you send tells the other station which sideband you're on.

A station whose FreeDV mode is carried inside another one (e.g. FreeDV sent over
NBeeTV) can report that as well: its entry in the Mode column of the Tools->FreeDV
Reporter window then shows both, e.g. "RADEV2 (NBeeTV)". A station that reports no
such mode, or stops reporting one, shows just its FreeDV mode as before.

By default, pushing Start sets the radio to the frequency FreeDV last used, and pushing Stop returns the radio to the
frequency and mode it had before Start. To leave the radio's frequency alone instead (FreeDV shows the radio's current
frequency on Start, and the radio stays where it is on Stop), uncheck "Save and restore the frequency on start and stop"
in Settings->Edit Settings->Rig Control. This applies to Hamlib, OmniRig and TCI.

*Note: in some setups (such as when using ALE), it is not preferred to have the reporting frequency automatically be 
in sync with the radio. For example, in the case of ALE, the radio's frequency changes multiple times per second while
waiting for a contact, which is faster than FreeDV can pull the latest from the radio (every five seconds). This can 
be disabled by enabling "Manual Frequency Reporting" in Settings->Edit Settings.*

The FreeDV Reporter window includes a **Message:** field that allows you to broadcast a
short status message (such as your location, antenna, or current activity) to other FreeDV
Reporter users. Type a message and click **Send** to broadcast it, or **Clear** to remove
the current message.

*Note: messages are only broadcast when reporting is enabled in Settings->Edit Settings->Reporting
and the **Reporting** toggle button in the main window is on.*

Messages are not saved automatically. To save a message for later reuse, right-click the
**Send** button to open a context menu with the following options:

* **Send and save message** — broadcasts the message and adds it to the saved list
* **Only save message** — adds the message to the saved list without sending it

Saved messages are kept in a drop-down list of up to 15 entries, sorted alphabetically.
Click the arrow on the **Message:** field to view and select from saved messages.
Right-clicking on any entry in the list opens a context menu with options to:

* **Add** a new message to the list
* **Edit** the selected message
* **Delete** the selected message from the list

FreeDV will also show the callsigns of previously received signals. To view those, click on the arrow
next to the last received callsign at the bottom of the window. These are in descending order by time
of receipt (i.e. the most recently received callsign will appear at the top of the list).

## Filtering the list of stations

As well as by band (the drop-down list at the bottom of the window), the FreeDV Reporter window can list only the
stations that match a filter. There are two kinds, which can be used on their own or together:

* A **Saved Filter** has a name, so you can keep several and choose between them. It's kept until you delete it. You
  can use one at a time, or several together.
* A **Quick Filter** is set from the column headings, for example to find a callsign or show only one mode. There's
  only ever one, and it never changes a Saved Filter.

FreeDV remembers both, and whether each was on, for next time.

### Saved Filters

* **Choosing one:** right-click the **SF** (Saved Filter) button at the bottom of the window and pick it from the list,
  which also turns it on. It's ticked in the list; choose it again to untick it, so that no Saved Filter is in use. While none is
  in use, a normal click on the button opens the list too.
* **Choosing several:** pick another from the list and it's added to those already ticked. A station is then listed
  only if it matches all of them, so small filters such as "Near" and "NoRX" can be combined instead of writing one
  big one. Choose a ticked one to untick it and leave the rest; **Untick all** at the end of the list unticks every
  one. The list opens again after each pick (Untick all included), so you can tick several in turn; press Esc
  or click elsewhere to close it.
* **Turning it off and on:** click the **SF** button, which turns all those chosen off or on together. Its funnel is
  filled blue while a Saved Filter is chosen, and the button is amber while it's on. Hover over it to see which
  filters are chosen.
* **Seeing what it filters:** while it's on, the headings of its columns show a blue funnel. On Linux,
  hovering over such a heading shows what it's filtered by.
* **Making one from what's listed now:** set a Quick Filter (see below) so that the list shows the stations you want,
  then choose Manage Filters->Save filter as..., also in every column heading's menu. The filter editor opens with its
  conditions filled in, to be given a name (and a description, if you like) and changed if need be. Once saved, it's
  turned on in place of the Quick Filter, so the list stays the same. If Saved Filters were on as well, the new one
  starts with their conditions too: everything the list is filtered by, apart from the band. With several Saved
  Filters on, you can also save them as one new filter without a Quick Filter. Once it's saved, the new filter is
  the only one ticked. The others aren't changed.
* **Making one from scratch:** choose Manage Filters->New... and add conditions, such as "Distance less than 1000km",
  "Status is not RX Only" or "Message starts with a number". A station is listed only if it matches all of them. The
  editor shows how many stations that is as you go.
* **Changing one:** Manage Filters->Edit lists all your Saved Filters, with those ticked at the top, and opens the
  one you pick, ticked or not. Those ticked stay ticked. If you change its name, **Save** renames it and **Save as
  new** keeps the original and makes another. When the filter you change is ticked, the new one takes its place in
  the stack. If a change makes a ticked filter conflict with the others, you're asked which to use, as when ticking
  it. Cancel leaves it saved but unticked.
* **Deleting one:** Manage Filters->Delete lists them the same way. Deleting a ticked filter leaves the others
  ticked.
* **Removing a condition:** click the bin at the end of its row, or select the row by clicking its number and press
  Delete.
* **Seeing the effect:** **Apply** saves the filter, leaving the editor open. A new or ticked filter is turned on. (Cancel doesn't undo what's
  been applied.)
* **Sharing:** Manage Filters->Export... writes copies of filters to files, to pass on to others or to use in another
  copy of FreeDV. Tick the ones you want (those you're using start ticked), and each is written to its own file in the
  folder shown. Ticking them there only picks them for export, so it doesn't matter if they conflict. Import... lists
  the filter files in that folder: tick those to copy in to your Saved Filters (see below for where they're kept).
  Those that would add a new filter start ticked; those with a name you already have are marked, and you're asked
  whether to overwrite or rename them if you tick them. Files that can't be used are greyed, saying why. **Browse...**
  picks files from another folder instead. The folder starts as FreeDV_Filters in your Documents folder (made the
  first time you export); **Change folder...** picks another, which is used from then on. You can also save a filter
  file straight into the Saved Filters folder: it's listed under its file name the next time you open the list, or as
  "Can't use" if it isn't a filter this version can use. Distances and frequencies in the file are in fixed units, so
  it works the same whichever units each station uses.
* **Examples:** FreeDV comes with a few. Manage Filters->Show example filters hides or shows them, and Restore example
  filters brings back any you've deleted.

Each Saved Filter is a small file, kept in the Saved Filters folder: every filter file in it is listed. The folder
can be changed in Settings->Edit Settings->Reporting (this doesn't move existing ones). It isn't the folder Import and
Export use, as that's for files passed between people.

### Quick Filters

A Quick Filter lasts until you change or clear it. To come back to it later, save it as a Saved Filter (see above).

Right-click a column's heading and choose a comparison. Repeat this on the same column or others to narrow the list
further, e.g. to a range of distances: a station is listed only if it matches everything you've set. The box where you
type the value shows how many stations it would leave, so a 0 shows straight away that it's too tight or mistyped.

* **Several values:** a callsign, locator, RX call or mode can be given several values, separated by spaces, e.g.
  "Callsign starts with G M 2" lists UK stations. It matches if any of them does; with "is not", "does not
  contain" or "does not start with", only if none of them does. A "/" is part of a callsign, as in M0/G4MKT.
* **Choosing from a list:** for the status, mode and version, the box also lists what the stations have now. Choosing a
  mode adds it to those already there.
* **Headings as compass points:** while the Hdg column shows compass points (N, NNE, NE...), its menu offers "Is",
  "Is not", "Contains" and "Does not contain" with compass points, rather than comparisons in degrees. Several can be
  given, e.g. "Is NE ENE E": a station matches if its heading is shown as one of them. "Contains E" lists every
  station with east in its compass point (NNE to SSE). Stations with no heading are only listed by "Is not" and "Does
  not contain".
  Filters in degrees keep working whichever the column shows, and a Saved Filter can have either.
* **Idle** is in the Last TX heading's menu. It's the time since a station last transmitted or, if it hasn't yet, since
  it connected. "Idle less than 30 minutes" hides stations that have been idle for longer.

The Saved Filter editor works the same way; there, Idle is an option of its own.

While there's a Quick Filter:

* The headings of its columns show an amber funnel. If the Saved Filter that's on filters that column too, the funnel
  is split: blue on the left, amber on the right. On Linux, hovering over such a heading shows what it's filtered by.
* **Turning it off and on:** click the **QF** (Quick Filter) button next to the SF button. Its funnel is filled
  amber while there's a Quick Filter, and the button is amber while it's on. Off, every station shows again but the Quick Filter is kept, and its headings' funnels turn grey, so you
  can briefly see what it's hiding. Changing it from a heading turns it back on.
* **Changing or removing one condition:** the ones that are set are ticked in the heading's menu. Choose one again and
  the box opens with its value, to change it, or to remove the condition with **Remove**. **Cancel** leaves it as it
  was. A condition with no value, such as "Starts with a number", is removed straight away. Added again later, a
  removed condition starts with the value it had.
* **Remove this column from Quick Filter**, in a heading's menu, removes everything set on that column.
* **Clear all columns from Quick Filter**, in any heading's menu, removes all of it.

With no Quick Filter, the QF button's funnel is grey and clicking it does nothing; its tooltip says how to set one.

### When the two conflict

A Quick Filter and a Saved Filter conflict when no station could ever match both, e.g. "Distance less than 1000km"
and "Distance more than 2000km". (A list that's just empty for now, say because a callsign you're looking for isn't
on, isn't a conflict.) Rather than leaving the list empty with no explanation:

* **Setting a Quick Filter** that conflicts with the Saved Filter that's on: it isn't applied. **Back** returns to
  the value to change it; **OK** leaves the Quick Filter as it was.
* **Turning a Saved Filter on**, by choosing it or with the SF button: the Saved Filter wins, and the whole Quick
  Filter is cleared, even while it's off.
* **Saving a Saved Filter** that conflicts with the Quick Filter: it's always saved, then you're asked which to keep.
  **Keep Quick Filter** leaves the saved one off; **Use Saved Filter** turns it on and clears the Quick Filter.

Two Saved Filters can conflict in the same way, for example "Near" (Distance less than 1000km) and "DX" (Distance
more than 2000km). If you choose one that conflicts with those already chosen, you're asked which to use for that
column, column by column. Only that column's conditions are left out of the filter you didn't pick; the rest of both
are still used, and the filter files aren't changed. **Cancel** doesn't add the new one. Your answer is kept for next
time. If you untick the other filter, the column's conditions are used again. Hover over the **SF** button to see
which filters have a column left out.

# QSO Logging

FreeDV supports integration with external logging utilities that support the WSJT-X logging protocol (for example,
[KLog](https://github.com/ea4k/klog). This can be enabled by going to Settings->Edit Settings->Reporting and enabling 
the "Enable QSO Logging" option. By default, it sends packets to "localhost" (127.0.0.1) port 2237, but this
can be changed if the logging computer is elsewhere on the network.

As WSJT-X does, FreeDV sends each logged contact both as a "QSO Logged" message and as a "Logged ADIF" message 
(an ADIF record of the contact, with mode DIGITALVOICE and submode FREEDV). Some logging programs, such as 
Log4OM, save contacts from the latter: in Log4OM, make sure that the option to import QSOs from WSJT-X's 
ADIF message (JT message #12) is enabled for the UDP connection that FreeDV sends to.

Once FreeDV decodes a callsign, it will appear in the drop-down list on the bottom of the main window. To log
this contact (or any other contact received by the application), simply choose that callsign from the list and
click the "Log QSO" button on the left side of the window. You will then see a dialog box that will let you 
enter any additional information about the contact. Upon clicking the OK button, this information will be 
transmitted to your logging tool.

You can also log a contact if they're using FreeDV Reporter. Simply left-click on a row in the FreeDV Reporter
window and then click on the Log QSO button. This will autofill the callsign, grid square/locator and frequency
from the FreeDV Reporter servers in the dialog box.

The last selected logging source (either the FreeDV Reporter window or the drop-down callsign list at the bottom
of the main window) is used for auto-filling of logging data. This is to avoid confusion (for instance, if a row 
in the main window is selected but it's intended to log from FreeDV Reporter instead).

# Time-Out Timer (TOT)

FreeDV contains a built-in time-out timer (TOT) that prevents the radio from transmitting for longer than the configured
period. By default, this is enabled and set to 180 seconds (3 minutes). Fifteen seconds prior to the timeout firing,
a window will appear along with a beep in your configured speakers or headset to allow you to either reset the timer
or finish up your transmission. 

If you desire a different timeout or want to disable the TOT, you can do so by going to Settings->Edit Settings->Rig Control
and changing the TOT related options in that tab.

# FreeDV Modes

The following table is a guide to the different modes, using
analog SSB and Skype as anchors for a rough guide to audio quality:

Mode | Min SNR | Fading | Latency | Speech Bandwidth | Speech Quality
--- | :---: | :---: | :---: | :---: | :---:
SSB | 0 | 8/10 | low | 2600 | 5/10
RADEV2 | -5 | 8/10 | low | 8000 | 7/10
Skype | - |- | medium | 8000 | 8/10

The Min SNR is roughly the SNR where you cannot converse without
repeating yourself.  The numbers above are on channels without fading
(AWGN channels like VHF radio).  For fading channels the minimum SNR
is a few dB higher. The Fading column shows how robust the mode is to
HF Fading channels, higher is more robust.

## FreeDV RADEV2

RADE is a new mode with state-of-the-art performance, it is a contraction of Radio AutoencoDEr so-named because the modulation encoding uses a Machine-Learning method where the modulation and demodulation are achieved by training on a large number of speech samples over a modelled radio channel with typical propagation disturbances in phase and amplitude as found in HF radio. The speech is synthesised using the FARGAN neural vocoder (Frame-wise Auto-Regressive GAN) where GAN is a Generative Adversarial Network).

Unlike the previous FreeDV modes which all use QPSK modulation, the RADEV2 modulation produces an analog phase-amplitude output without defined constellation points. It has been chosen as it offers a combination of high speech quality together with reduced RF bandwidth and good resistance to fading and multipath HF radio channels.

# Tools Menu

## Tools - Filter

This section describes features on Tools-Filter.  

Control | Description
 -------------------------- | ------------------------------------------------------------------------ |
Noise Suppression | Enable noise suppression, de-reverberation, AGC of mic signal using the Speex pre-processor

Auto EQ (Automatic Equalization) adjusts the input speech spectrum to best fit the speech codec. It can remove annoying bass artifacts and make the codec speech easier to understand.

Bass/Mid/Treble (for both microphone and speaker) can also be adjusted here, either with the arrow keys or your
mouse. A graph displaying the frequency response of the signal based on your current settings will display in
this window as well.

* [Blog Post on Auto EQ Part 1](http://www.rowetel.com/?p=6778)
* [Blog Post on Auto EQ Part 2](http://www.rowetel.com/?p=6860)

## Settings - Edit Settings

Settings can be changed while FreeDV is running, and take effect when OK or Apply is pressed:

* Changes to the sound devices, or to the FIFO size, briefly restart the audio. Recordings and file playback are stopped, and FreeDV needs to sync again.
* Changes to CAT control, PTT or frequency/mode control reconnect to the radio. As when FreeDV stops and starts, the radio may first go back to the frequency it had before FreeDV was started, and is then set to FreeDV's frequency.
* Changes to reporting reconnect to PSK Reporter, FreeDV Reporter and the other reporting services.

While transmitting (or using the voice keyer or Tune), changes like these are saved but only applied once FreeDV is back on receive. The Setup Wizard and the configuration import and reset options remain unavailable until FreeDV is stopped.

### Modem Options

Control | Description
 ------------------------------ | ----------------------------------------------------------------------------- |
Clipping | Increases the average power. Ensure your transmitter can handle high RMS powers before using!
TX Band Pass Filter | Reduces TX spectrum bandwidth

# Helping Improve FreeDV

If you have an interesting test case, for example:

1. FreeDV working poorly with a particular person or microphone.
1. Poor over the air performance on a fast fading channel.
1. Problems with sync on strong signals.
1. A comparison with SSB.

Please send the developers an off air recording of the signal.  FreeDV can record files from your radio using Tools-Record File from Radio.  A recording of 30 to 60 seconds is most useful.

With a recording we can reproduce your exact problem.  If we can reproduce it we can fix it. Recordings are much more useful than anecdotes or subjective reports like "FreeDV doesn't work", "SSB is better", or "On 23 December it didn't work well on grid location XYZ".  With subjective reports problems are impossible to reproduce, cannot be fixed, and you are unlikely to get the attention of the developers.

# Multiple Panes in GUI window

It is possible to have multiple panes opened within the GUI window for example, to observe both the Waterfall and Spectrum Tabs. New panes may be added above, below, left or right of existing panes.

A new visible pane is created by hovering the cursor over the required Tab, click and hold the left mouse button and drag the Tab to the required position and releasing the mouse button. If currently two panes are stacked vertically a third pane may be added either beside either pane or to the left/right of both panes.  If the Tab is required adjacent to both panes then it must be dragged to the left/right of the junction of the existing Tabs.

As the Tab is dragged into position a faint blue/gray image will show the position to be occupied by the pane. Panes may be relocated back to the menu bar by a similar process.

Tabs can be resized as required by hovering the cursor over the border and clicking and holding the left mouse button and dragging to required size.

By default, the tab layout is not saved. However, by enabling experimental features (see [Experimental Features](#experimental-features)), experimental support for
saving and restoring the tab layout will be enabled. This has not been well tested and may have hidden bugs or other issues.

![Multiple Panes](contrib/multiple_panes.png)

# Advanced/Developer Features

## Stats Window

Located on the lower left hand side of the main screen.

Term | Notes
--- | --- |
Bits | Number of bits demodulated
Errs | Number of bit errors detected
Resyncs | Number of times the demodulator has resynced
ClkOff | Estimated sample clock offset in parts per million
FreqOff | Estimated frequency offset in Hz
Sync | Sync metric

The sample clock offset is the estimated difference between the
modulator (TX) and demodulator (RX) sample clocks.  For example if the
transmit station sound card is sampling at 44000 Hz and the receive
station sound card 44001 Hz, the sample clock offset would be
((44000-44001)/44000)*1E6 = 22.7 ppm.

## Sound Card Debug

These features were added to help diagnose sound card issues during development.

### Settings - Edit Settings dialog:

Debug FIFO and PortAudio counters: used for debugging audio
problems.  

The PortAudio counters (PortAudio1 and PortAudio2) should not
increment when running in TX or RX, as this indicates samples are
being lost by the sound driver which will lead to sync problems.

The Fifo counter outempty1 counter should not increment during
TX, as this indicates FreeDV is not supplying samples fast enough to
the PortAudio drivers.  The results will be resyncs at the receiver.

Check these counters by pressing Start, then Reset them and observe
the counters for 30 seconds.

If the PortAudio counters are incrementing on receive try:

  1. Adjusting framesPerBuffer; try 0, 128, 256, 512, 1024.

  1. Shut down other applications that might be using audio, such as
  Skype or your web browser.

  1. A different sound card rate such as 44.1kHz instead of 48kHz.

  If the outempty1 counter is incrementing on transmit try increasing
  the FifoSize.

  The txThreadPriority checkbox reduces the priority of the main txRX
  thread in FreeDV which may help the sound driver thread process
  samples.

  The txRXDumpTiming check box dumps timing information to a console.
  Each number is how many ms the txRXThread took to run.

  The txRXDumpTiming check box dumps the number of samples free in the
  TX FIFO sending samples to the TX.  If this hits zero, your TX audio
  will break up and the RX will lose sync.  TX audio break up will
  also occur if you see "outfifo1" being incremented on the "Fifo"
  line during TX.  Try increasing the FifoSize.

## Full Duplex Testing with loopback

Settings - Edit Settings - Half Duplex check box

FreeDV GUI can operate in full duplex mode which is useful for
development or listening to your own FreeDV signal as only one PC is
required.  Normal operation is half duplex.

TX and RX signals can be looped back via an analog connection between
the sound cards.

On Linux, using the ALSA loopback module:
```
  $ sudo modprobe snd-aloop
  $ ./freedv

  In Tools - Audio Config - Receive Tab  - From Radio select -> Loopback: Loopback PCM (hw:1,0)
                          - Transmit Tab - To Radio select   -> Loopback: Loopback PCM (hw:1,1)
```

## Experimental Features

Occasionally there are some features that may be unstable or otherwise not ready to officially be released.
To experiment with these features, you can go to Settings->Edit Settings->Debugging and enable "Enable Experimental
Features". Note that if you have problems after enabling this setting, it is recommended to disable it again to
verify that an experimental feature is not causing trouble. (Additionally, if you're able to confirm that
an experimental feature is causing problems, please file a bug report!)

# Tips

1. The space bar can be used to toggle PTT.
1. You can left click on the main window to adjust tuning. The vertical red line on the frequency scale will show the current center frequency and FreeDV will automatically track any drift once it syncs.

# Common Problems

## FreeDV Sets Radio To Wrong Mode

By default, FreeDV attempts to set the radio's mode to DIGU/USB-D. Some radios do not support data modes and only have USB. For these, you can go to Settings->Edit Settings->Rig Control and check the
"Use USB instead of DIGU" option. This will cause FreeDV to use the standard USB mode for rig control instead.

Note that for best results, your radio should have all processing disabled if you're using the standard USB mode. This
disabling of processing typically takes place when using data mode.

## Overdriving Transmit Level

This is a very common problem for first time FreeDV users.  Adjust your transmit levels so the ALC is just being nudged. More power is not better with FreeDV.  An overdriven signal will have poor SNR at the receiver.  

## I can't set up FreeDV, especially the Sound Cards

This can be challenging the first time around:

1. Try a receive only (one audio card) set up first.

1. Ask someone who already runs FreeDV for help.

1. If you don't know anyone local, ask for help on the digital voice
mailing list.  Be specific about the hardware you have and the exact
nature of your problem.

## Hamlib does not work with my Icom radio

The most common issue with Icom radios is that the CI-V address configured
in FreeDV does not match the address configured in the radio. Ensure that
the CI-V address in both FreeDV and on the radio are the same. If "00" is
used on the FreeDV side, ensure that the "CI-V Transceive" option is enabled
on the radio or else the radio will not respond to requests directed to that
address.

On newer radios (e.g. 7300, 7610), you may also need to set "CI-V USB Echo Back" 
to ON as this may be set to OFF by default.

## Hamlib seems not reliable on my Linux machine

Some Linux distributions come with pre-installed software that may try to use
serial ports that your radio creates. You may have problems initialising your radio
or CAT control via hamlib may seem unreliable or time out.

*Brltty* is software that looks on serial ports for a Braille device which will also
upset CAT communication with your radio. Typically this is seen as a timeout error windw
from hamlib.

Stop BRLTTY as follows:

```
sudo systemctl stop brltty-udev.service
sudo systemctl disable brltty.service
sudo systemctl mask brltty-udev.service
```

BRLTTY is the most common cause of communication problems but it's also been reported
that in some cases ModemManager can give trouble.

*ModemManager* is on some Ubuntu based distributions and it will try to reset a modem
by sending AT commands which will upset your radio.

Stop ModemManager as follows:

```
sudo systemctl stop ModemManager
sudo systemctl disable ModemManager
sudo systemctl mask ModemManager
```

## I'm using OmniRig and have problems with rig control

If you're using OmniRig and have problems getting rig control to work, please attempt
to update the INI files for OmniRig. These can be found by going [here](https://dxatlas.com/Download.asp)
and clicking on the "INI files for OmniRig" link. There may also be a newer OmniRig version
available at that same link which could work better if you are running an older version.

## I need help with my radio or rig interface

There are many radios, many computers, and many sound cards.  It is
impossible to test them all. Many radios have intricate menus with
custom settings.  It is unreasonable to expect the authors of FreeDV to
have special knowledge of your exact hardware.

However someone may have worked through the same problem as you.  Ask
on the digital voice mailing list.

## Can't hear anything on receive

Many FreeDV modes will not play any audio if there is no valid signal.
You may also have squelch set too high.  In some modes the **Analog**
button will let you hear the received signal from the SSB radio.

Try the Test Wave Files above to get a feel for what a FreeDV signal
looks and sounds like.

## Hearing myself whenever I transmit

Verify audio device settings in FreeDV. If your audio settings are correct,
there are a few other possibilities:

1. If on Windows, make sure all audio effects are disabled on all devices used with FreeDV.
2. Turn off TX monitoring (right-click on XMIT button and make sure "Monitor transmitted audio" is unchecked).

## The signal is strong but FreeDV won't get sync and decode

Do you have the correct sideband? See USB or LSB section.

Is it a FreeDV signal?  SSTV uses similar frequencies. To understand what FreeDV sounds like, see the Test Wave Files section.

## PTT doesn't work.  It works with Fldigi and other Hamlib applications.

Many people struggle with initial CAT control and PTT setup:

1. Read the "CAT/PTT Configuration" section above.

1. Try the "Test PTT" button inside Tools->CAT and PTT Config.

1. Check your rig serial settings.  Did you change them from defaults
for another program?

1. Linux version: do you have permissions for the serial port?  Are you a member
of the ```dialout``` group?

1. Ask someone who already uses FreeDV to help.

1. Contact the digital voice mailing list.  Be specific about your
hardware, what you have tried, and the exact nature of the problem.

## I'm on Windows and serial port PTT doesn't work with my USB to serial adapter.

Please verify that you are running the correct drivers for the USB to serial adapter
that you're using. Information and download links for the drivers used by the most
common devices can be found [here](https://www.miklor.com/COM/UV_Drivers.php). 

While it is preferred to use devices that use authorized/original versions of the
various USB to serial chipsets, it is possible to use some cloned devices with 
older drivers. When doing this, you may also need to force Windows to use an older 
version of a driver instead of automatically updating the driver on reboot. See
[here](https://wethegeek.com/how-to-disable-automatic-driver-updates-in-windows-10/)
for instructions on doing so in Windows 10. For Windows 8:

1. Search for "Change device" in the Windows 8 Start menu.
1. Click on where it says "Change device installation settings".
1. Select the "No, let me choose what to do" option.
1. Check the "automatically get the device app" option, then click Save changes to save the settings you just chose.

## I installed a new version and FreeDV stopped working

You may need to clean out the previous configuration.  Try Tools - Restore Defaults.  Set up your sound cards again with Tools - Audio Config.

## FreeDV crashes when I press Start

Have you removed/changed USB audio devices? If you remove/change USB audio devices without pressing Tools - Audio Config, FreeDV may crash.  See Changing Audio Devices above.

## FreeDV can't be opened on macOS because the developer cannot be verified

From January 2020 Apple is enforcing notarization for all macOS applications. While official releases of FreeDV are signed,
other types of builds may not be. This may result in a dialog box similar to the below:

![Notarization Error](contrib/osx_notarization1.png)

(or on later releases of macOS) a message indicating that the FreeDV binary is "corrupt". To override the notarization requirement
and execute FreeDV, run the following from Terminal:

```
xattr -d com.apple.quarantine FreeDV.app
```
or
```
xattr -d -r com.apple.quarantine FreeDV.app
```

## I'm on a Mac and my preferred audio device isn't appearing

macOS has a longstanding issue that prevents certain audio devices from appearing. More info [here](http://www.w1hkj.com/files/fldigi/AppleAudioCodec.html).

## FreeDV doesn't preserve window positions on Linux

Many Linux distributions are switching away from X11 and towards a new GUI system known as Wayland.
Wayland explicitly does not support window positioning by applications, instead leaving it to the user's
compositor to control window positioning. You can force use of X11 via the Xwayland compatibility layer
by adding `GDK_BACKEND=x11` to your environment to regain the ability to preserve window positioning
if desired.

# Converting this document to PDF

For the Linux inclined:
```
$ pandoc USER_MANUAL.md -o USER_MANUAL.pdf "-fmarkdown-implicit_figures -o" \
--from=markdown -V geometry:margin=.4in --toc --highlight-style=espresso
```

# Glossary

Term | Notes
------- | ---------------------------------------------------------------------------------------------
AWGN | Additive White Gaussian Noise - a channel with just noise and no fading (like VHF)
FEC | Forward Error Correction - extra bits to we send to protect the speech codec bits
LDPC | Low Density Parity Check Codes - a family of powerful FEC codes

# Release Notes

## V3.1.0 TBD 2027

1. Enhancements:
    * Add support for TCI (Transceiver Control Interface). (PR #1679, #1681, #1727) - thanks @sq9fk!

## V3.0.1 TBD 2027

1. Feature enhancements:
    * FreeDV Reporter: Display the user's containing mode if provided by their client. (PR #1722)
    * FreeDV Reporter: add Saved Filters, chosen and turned off and on with one button, and shared as files. Filters set from a column's heading are now one Quick Filter, with more comparisons, which can be saved as Saved Filters. The idle filter is now in the Last TX heading's menu and in Saved Filters, so needs to be set up again if it was on; column filters from earlier versions aren't carried over. (PR #1689)
2. Bugfixes:
    * Switch to the band's sideband, not the station's, when going to analog (PR #1718)
    * AppImage: use the system's GTK where there's a usable one (PR #1716)
    * macOS: don't treat a Mac with no microphone as an audio engine error (PR #1729)
    * Windows: don't show an error at startup when there's no microphone (PR #1728) - thanks @sq9fk!
3. Other:
    * Add attribution for current FreeDV app icon. (PR #1717) - thanks @peterbmarks!

## V3.0.0 December 2026

1. Enhancements:
    * RADEV2: Standardize mode as USB. (PR #1397, #1454, #1654) - thanks @barjac!
    * Combine all configuration into Settings->Edit Settings. (PR #1418, #1511)
    * Rework Easy Setup window into new Setup Wizard. (PR #1418, #1432, #1513)
    * Add ability to record both the raw and decoded RX audio. (PR #1501)
    * Linux/PulseAudio: Show friendlier device names in configuration windows. (PR #1508)
    * Add ability to import configuration from WSJT-X/WS/JTDX/JS8Call. (PR #1513, #1539)
    * Add dark mode support for Windows. (PR #1518, #1529, #1560)
    * Add infrastructure for translating FreeDV into other languages. (PR #1526)
    * Hamlib: only allow selecting a PTT serial device when using RTS or DTR for PTT. (PR #1544)
    * Improved ease of use when adjusting predefined frequencies. (PR #1570, #1581) - thanks @barjac!
    * Improved Level metering and AGC for easier input level adjustment. (PR #1532, #1599, #1604) - thanks @barjac!
    * Hamlib/OmniRig: add option to disable saving and restoring the radio's frequency on start and stop. (PR #1600)
    * RADE: fill in the missing high frequencies when transmitting with an 8 kHz mic (e.g. a Bluetooth headset). (PR #1614)
    * Settings: apply half duplex and the VOX tone immediately while running, allow changing the PTT key and TX/RX delay, and note which settings take effect the next time FreeDV starts. (PR #1631)
    * Settings: apply every setting while running, restarting the audio or reconnecting to the radio and reporting services as needed, once back on receive. (PR #1632, #1649, #1690) - thanks @barjac!
    * Settings: optionally show frequencies as the center of the signal (dial + 1.5kHz) instead of the radio's dial frequency. (PR #1675) - thanks @barjac!
    * FreeDV Reporter: report which sideband (USB or LSB) the radio is on. (PR #1644, #1685) - thanks @barjac!
    * Spectrum and Waterfall: show ">>>" or "<<<" beside the tuning line when a received RADE signal is too far off the frequency FreeDV is tuned to. (PR #1664)
    * Reporting: take callsigns of up to 32 characters, including prefixes and suffixes, which RADEV2 carries. (Longer callsigns take longer to appear to other stations.) (PR #1664)
    * Move every Predefined Frequency below 10 MHz down by 3 kHz, except for 60 meters (one time only). (PR #1663)
    * Hamlib: Add serial flow control option. (PR #1699)
2. Bugfixes:
    * Fix silence being mixed into the first half second of each transmission, and holes in the signal at its start. (PR #1562)
    * Hamlib/OmniRig: fix the radio sometimes being put back on FreeDV's frequency after being tuned elsewhere just after Start. (PR #1632)
    * FreeDV Reporter: show the tip over a station's frequency on macOS, and keep the tip over a long message from closing as soon as the mouse moves on Linux. (PR #1685)
    * Settings: recognise a frequency that's already in the Predefined Frequencies list however it's typed (e.g. 10.136 for 10.1360), so that it isn't added a second time and can be removed. (PR #1646)
    * Settings and Setup Wizard: with reporting on, require a callsign and a valid grid square/locator before saving, and show a grid square that isn't one in red. The Setup Wizard says when a grid square imported from another program isn't one, instead of importing it. (PR #1655, #1659)
    * Settings: let a frequency too small to show, saved by an earlier version, be removed from the list. (PR #1660)
    * Settings and Setup Wizard: with reporting on, require a callsign FreeDV Reporter accepts, and show one it won't in red. The Setup Wizard says when a callsign imported from another program isn't one, instead of importing it. (PR #1670, #1672)
    * Various memory safety improvements. (PR #1687)
    * Hamlib: with Serial Handshake set to None or XONXOFF, turn RTS off so that radios which take it as PTT don't transmit. (PR #1705)
    * FreeDV Reporter: "Force RX Only reporting" no longer stops FreeDV from transmitting (including with the PTT key); it only keeps transmissions off FreeDV Reporter. (PR #1704)
    * FreeDV Reporter: fix a crash when the list is sorted by Msg and two or more stations have no message. (PR #1706)
    * Fix race condition involving frequency unit changes. (PR #1707)
    * FreeDV Reporter: don't select the station under the mouse when the list gains focus without a click. (PR #1611)
    * Fix waterfall going black when the received audio level is very low. (PR #1618)
    * Windows: stop busy-waiting in the audio threads, which increased CPU usage in 2.4.1. (PR #1617)
    * Let the radio's audio finish before releasing PTT in modes other than RADE, and don't play what's left into the radio after it returns to receive. (PR #1622)
    * Fix various audio thread races and teardown gaps. (PR #1620)
    * Send WSJT-X's Logged ADIF message when a QSO is logged, so that logging programs which save contacts from it (e.g. Log4OM) log FreeDV contacts automatically. (PR #1624)
    * Fix memory corruption in the waterfall after a mode change, and in the RF spectrum with large audio blocks. (PR #1626)
    * Fix races between audio engine error reports and FreeDV starting, stopping or exiting. (PR #1626)
    * Fix a voice keyer recording being left unreadable when a new one is started before it's stopped, or corrupted when the new one is to the same file. (PR #1626)
    * Fix the PTT dialog's Test button leaving a radio connection running after each test. (PR #1626)
    * Cover a briefly late microphone with silence rather than leaving a gap in the transmitted signal. (PR #1621)
    * Fix intermittent dropouts drawn in the Frm Radio, Frm Mic and Frm Decoder plots, and their traces falling behind the audio. (PR #1628)
    * Hamlib: fix rigctld sometimes dropping FreeDV's connection when Test PTT is clicked again, Start follows Stop quickly, or another program disconnects from rigctld, just as FreeDV connects. (PR #1634)
    * Fix Test PTT becoming usable again before the radio was unkeyed and the serial port closed, when using serial port or OmniRig PTT. (PR #1636)
    * Stop the play file and any recording when the modem stops. (PR #1642)
    * Refuse what isn't a number instead of saving stack garbage. (PR #1643, #1648)
    * FreeDV Reporter (macOS): leave no station selected when the selected one's row is hidden by a filter or removed, rather than selecting the station below it. (PR #1647)
    * FreeDV Reporter: fix a crash when the server reports a station that's already connected. (PR #1645)
    * Linux: warn when the sound server moves FreeDV's audio to another device. (PR #1652)
    * Keep windows where they were left on displays above or to the left of the main one, or further right than 2048 pixels, while still bringing back any that are no longer on a display. (PR #1650)
    * Settings: refuse a grid square that isn't one. (PR #1656)
    * Easy Setup and Audio Options: refuse a grid square or sample rate that isn't one, keeping the value the box was given; a device listing no sample rates uses its own default, and the audio Test buttons use the rate of the device being tested. (PR #1657)
    * Audio Config: fix a crash when the GUI is slow to draw a Test button's plot. (PR #1680) - thanks @sq9fk!
    * Settings: don't list a frequency too small to show. (PR #1660)
    * Rig control: bounds-check the Hamlib model list, and make a second serial connect a no-op. (PR #1661)
    * Fix PTT input, Reporter queue and Time-Out Timer callbacks that outlive their objects. (PR #1668)
    * Reporting: refuse a callsign that FreeDV Reporter won't accept, and when its server refuses the one FreeDV has, say so and show the other stations instead of an empty list. Received callsigns are only reported when the whole text is one. (PR #1670)
    * OmniRig: don't sometimes ignore the radio's first frequency report after connecting. (PR #1683) - thanks @sq9fk!
    * Play the end of the EOO instead of discarding it when it doesn't fill a whole sound card buffer. (PR #1686) - thanks @sq9fk!
    * Linux/AppImage: use the system's GTK where there's a usable one, keeping the bundled one only as a fallback. Fixes menus opening the wrong drop-down on KDE Plasma Wayland. `FREEDV_APPIMAGE_GTK=system` or `bundled` chooses one regardless. (PR #1716)
3. Build system:
    * Update wxWidgets to 3.4.0. (PR #1560, #1556, #1691)
    * CI: only build with PGO, run the tests and report coverage on merges; other pushes get unsigned packages to try out. (PR #1563, #1585)
    * Various packaging improvements. (PR #1695, #1696, #1697)
    * Build the macOS DMG as ULFO. (PR #1639)
    * Match log message formats to their arguments, so that FreeDV builds when freedv-backend checks them. (PR #1682)
4. Documentation:
    * User manual: Update reference to Experimental Features section. (PR #1613)
    * User manual: Explain why the sound server can move FreeDV's audio on Linux, and the audio problems caused by several USB audio devices sharing a hub. (PR #1652)
5. Other:
    * Remove legacy FreeDV modes (700D/700E/1600). (PR #1407, #1411, #1415)
    * Add automated tests of the user interface: Setup Wizard, FreeDV Reporter, Settings, main, Log QSO, Start Recording and Filter windows, plots, audio device errors, serial port PTT and rig control. (PR #1544, #1546, #1548, #1550, #1551, #1553, #1554, #1556, #1588, #1595)
    * Run the automated user interface tests, and report test coverage, as part of CI. (PR #1556)
    * Run the automated user interface tests on macOS. (PR #1563)
    * Run the automated user interface tests on Windows. (PR #1566, #1607)
    * Remove unused plot, main window and FreeDV Reporter code. (PR #1556)
    * Settings: play back audio input tests through the speaker/headphones instead of the radio. (PR #1548)
    * Add tests of whole transmissions through the TX/RX threads without sound cards, and diagnostics for rade_loss test failures. (PR #1562)
    * Add translations for Swedish, Brazilian Portuguese and Latvian. (PR #1615)
    * Additional data race cleanup. (PR #1616)
    * Settings: remove the txRxThreadPriority, txRxDumpTiming and APiVerbose debugging options, which had no effect. (PR #1632)
    * Add tests of audio device and engine thread safety, re-recording a voice keyer message, and Settings' Test PTT. (PR #1625)
    * Add new FreeDV application icon. (PR #1641)
    * Add tests covering more of FreeDV Reporter, Settings, the Setup Wizard, the main window and the configuration code, and remove unused plot and main window code. (PR #1646)
    * Remove RADEV1 in favour of RADEV2, including its sample file (now a RADEV2 one). (PR #1664)

*Note: Legacy FreeDV modes (700D/700E/1600) have been removed due to low use, as has RADEV1 in favour of RADEV2. FreeDV 2.4.x is still available if one wishes to operate these modes.*

## Earlier than V3.0.0

See [this](https://github.com/freedv/freedv-gui/blob/master/CHANGELOG_OLD.md) for more information about changes in versions prior to 3.0.0.

# References

* [FreeDV Web site](http://freedv.org)
* [FreeDV Technology Overview](https://github.com/drowe67/codec2/blob/master/README_freedv.md)
* [Digitalvoice mailing list](https://groups.google.com/forum/#!forum/digitalvoice)
 
