// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: FIX94 and the Nintendont contributors, used with permission
// SPDX-License-Identifier: GPL-3.0-or-later
// Made by tools/make_builtin_pads.py from vendor-nintendont-controllers: do not edit.
#include "riftwii/builtinpads.hpp"

namespace riftwii {

const BuiltinPad kBuiltinPads[] = {
    {0x00790006u, "Generic USB Gamepad", "controller_Genreic_USB_Gamepad_PID=0079_VID=0006.ini", 0u, 1132u},
    {0x00791800u, "Mayflash WiiU Pro Controller Adapter - W009", "nintendont_wiiuprousb.ini", 1132u, 338u},
    {0x0079181Cu, "UnderControl Switch", "controller_UnderControl_Switch.ini", 1470u, 276u},
    {0x00791846u, "Generic GC Controller Adapter", "controller_Generic_GC Controller Adapter.ini", 1746u, 782u},
    {0x044FB303u, "Logitech Thrustmaster Firestorm Dual Analog 2", "controller_Thrustmaster_Firestorm_Dual_Analog_2.ini", 2528u, 302u},
    {0x044FB315u, "Thrustmaster Dual Analog 4", "controller_Thrustmaster_Dual_Analog_4.ini", 2830u, 272u},
    {0x044FD007u, "Thrustmaster T-Wireless", "controller_Thrustmaster_T-Wireless.ini", 3102u, 292u},
    {0x045E001Bu, "Microsoft Sidewinder Force Feedback 2 Joystick", "controller_Microsoft_Sidewinder_Forcefeedback_2_Joystick.ini", 3394u, 295u},
    {0x045E0038u, "Microsoft Sidewinder Precision 2 Joystick", "controller_Microsoft_Sidewinder_Precision_2_Joystick.ini", 3689u, 290u},
    {0x046DC216u, "Logitech F310", "controller_Logitech_F310.ini", 3979u, 452u},
    {0x046DC218u, "Logitech RumblePad 2 and Rumble Gamepad F510", "controller_Logitech_RumblePad_2_and_Rumble_Gamepad_F510.ini", 4431u, 301u},
    {0x046DC219u, "Logitech Cordless Rumblepad 2", "controller_Logitech_Cordless_Rumblepad_2.ini", 4732u, 298u},
    {0x047D4005u, "Gravis Eliminator GamePad Pro", "controller_Gravis_Eliminator_GamePad_Pro.ini", 5030u, 1024u},
    {0x047D4006u, "Gravis Eliminator AfterShock", "controller_Gravis_Eliminator_AfterShock.ini", 6054u, 1047u},
    {0x054C0268u, "DualShock 3", "controller_ps3.ini", 7101u, 359u},
    {0x054C05C4u, "DualShock 4v1", "controller_ps4.ini", 7460u, 552u},
    {0x054C05C5u, "CronusMax Xbox360 Adapter", "controller_CronusMax_Xbox360_Adapter.ini", 8012u, 282u},
    {0x054C09CCu, "DualShock 4v2", "controller_ps4v2.ini", 8294u, 552u},
    {0x054C0CE6u, "DualSense", "controller_ps5.ini", 8846u, 408u},
    {0x054C0DF2u, "DualSense Edge", "controller_ps5_edge.ini", 9254u, 413u},
    {0x0583A009u, "Genius MaxFire G-12U VIBRATION", "controller_Genius_MaxFire G-12UV.ini", 9667u, 305u},
    {0x06A3040Bu, "Saitek P990 Dual Analog pad", "Saitek_P990_Dual_Analog_pad.ini", 9972u, 241u},
    {0x08100001u, "PS2 Controller", "controller_ps2.ini", 10213u, 472u},
    {0x08100003u, "Trust Predator Gamepad", "controller_Trust_Predator_Gamepad.ini", 10685u, 271u},
    {0x0810E501u, "Generic USB Gamepad", "controller_Generic_USB_Gamepad_PID=0810_VID=e501.ini", 10956u, 1016u},
    {0x092503E8u, "Mayflash CCPro USB Adapter - PC045", "controller_Mayflash_wiiccprousb-PC045.ini", 11972u, 353u},
    {0x09262526u, "Mayflash 3 in 1 Magic Joy Box", "controller_Mayflash_3_in_1_Magic_Joy_Box.ini", 12325u, 311u},
    {0x09557210u, "Nvidia Shield", "controller_Nvidia_Shield.ini", 12636u, 313u},
    {0x0C120EF9u, "Brook PS3/PS4 fighting board", "controller_brook_ps3_4_fighting_board.ini", 12949u, 307u},
    {0x0E6F0185u, "Switch Wired Game Cube", "controller_switch_gamecube.ini", 13256u, 297u},
    {0x0F0D0011u, "Hori Real Arcade Pro 3 SA", "controller_Hori_Real_Arcade_Pro_3_SA.ini", 13553u, 217u},
    {0x0F0D00AAu, "Brook Zero Pi Easy fighting board", "controller_brook_zero_pi_easy.ini", 13770u, 311u},
    {0x1A340836u, "PDP Afterglow AP.1 Controller for PS3", "controller_PDP_Afterglow_AP_1_Controller_for_PS3.ini", 14081u, 306u},
    {0x1D790301u, "MayFlash Wii CC USB Adapter - PC052", "controller_Mayflash_wiiccusb-PC052.ini", 14387u, 306u},
    {0x20029000u, "8Bitdo NES30 Pro", "controller_8Bitdo_NES30_Pro.ini", 14693u, 302u},
    {0x20060118u, "Trio Linker Plus II", "controller_Trio_Linker_Plus_II.ini", 14995u, 266u},
    {0x20D6CA6Du, "POWER A WIRED PS3 Controller", "controller_PowerA_Wired_PS3.ini", 15261u, 463u},
    {0x25F083C1u, "Gioteck SC-1", "controller_Gioteck_SC-1.ini", 15724u, 271u},
    {0x2C222000u, "Controller (QANBA DRONE ARCADE JOYSTICK / PS4 mode)", "controller_Qanba_Drone_N2.ini", 15995u, 848u},
    {0x77010003u, "Trio Linker V1", "nintendont_triolinker1.ini", 16843u, 218u},
};

const std::size_t kBuiltinPadCount = sizeof(kBuiltinPads) / sizeof(kBuiltinPads[0]);
const std::size_t kBuiltinPadTextBytes = 17061u;

}  // namespace riftwii
