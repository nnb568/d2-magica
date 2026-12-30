#pragma once

#ifndef MAGICKA_SHARED_VFX_SPRITES_HPP
#define MAGICKA_SHARED_VFX_SPRITES_HPP

#include <cmath>
#include <cstdint>

namespace magicka::vfx_sprites {

// DC6 draw modes (Missiles.txt / Overlay modes).
constexpr std::uint8_t kDrawModeTrans50 = 1;
constexpr std::uint8_t kDrawModeTrans75 = 2;
constexpr std::uint8_t kDrawModeAdditive = 3;
constexpr std::uint8_t kDrawModeOpaque = 5;

struct FrameInfo {
    std::uint16_t width;
    std::uint16_t height;
    std::uint8_t draw_mode;
};

constexpr char kBeamsPath[] = "data\\global\\ui\\magicka\\vfx_beams";
constexpr std::int32_t kBeamsFrameCount = 240;
constexpr std::int32_t kBeamArcaneBase = 0;
constexpr std::int32_t kBeamArcaneCount = 16;
constexpr std::int32_t kBeamLifeBase = 16;
constexpr std::int32_t kBeamLifeCount = 16;
constexpr std::int32_t kBeamHaloArcaneBase = 32;
constexpr std::int32_t kBeamHaloArcaneCount = 16;
constexpr std::int32_t kBeamHaloLifeBase = 48;
constexpr std::int32_t kBeamHaloLifeCount = 16;
constexpr std::int32_t kBeamFireBase = 64;
constexpr std::int32_t kBeamFireCount = 16;
constexpr std::int32_t kBeamWaterBase = 80;
constexpr std::int32_t kBeamWaterCount = 16;
constexpr std::int32_t kBeamColdBase = 96;
constexpr std::int32_t kBeamColdCount = 16;
constexpr std::int32_t kBeamSteamBase = 112;
constexpr std::int32_t kBeamSteamCount = 16;
constexpr std::int32_t kBeamPoisonBase = 128;
constexpr std::int32_t kBeamPoisonCount = 16;
constexpr std::int32_t kBeamLightningBase = 144;
constexpr std::int32_t kBeamLightningCount = 16;
constexpr std::int32_t kBeamLightningLifeBase = 160;
constexpr std::int32_t kBeamLightningLifeCount = 16;
constexpr std::int32_t kLightningBoltABase = 176;
constexpr std::int32_t kLightningBoltACount = 16;
constexpr std::int32_t kLightningBoltBBase = 192;
constexpr std::int32_t kLightningBoltBCount = 16;
constexpr std::int32_t kLightningBoltFireBase = 208;
constexpr std::int32_t kLightningBoltFireCount = 16;
constexpr std::int32_t kLightningBoltColdBase = 224;
constexpr std::int32_t kLightningBoltColdCount = 16;
constexpr FrameInfo kBeamsFrames[] = {
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {64, 64, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
    {60, 60, 3},
};

constexpr char kParticlesPath[] = "data\\global\\ui\\magicka\\vfx_particles";
constexpr std::int32_t kParticlesFrameCount = 218;
constexpr std::int32_t kFireExplBase = 0;
constexpr std::int32_t kFireExplCount = 8;
constexpr std::int32_t kFireSprayBase = 8;
constexpr std::int32_t kFireSprayCount = 8;
constexpr std::int32_t kFireTongueBase = 16;
constexpr std::int32_t kFireTongueCount = 4;
constexpr std::int32_t kColdMistBase = 20;
constexpr std::int32_t kColdMistCount = 8;
constexpr std::int32_t kColdSmallBase = 28;
constexpr std::int32_t kColdSmallCount = 6;
constexpr std::int32_t kWaterSplashBase = 34;
constexpr std::int32_t kWaterSplashCount = 6;
constexpr std::int32_t kWaterSmallBase = 40;
constexpr std::int32_t kWaterSmallCount = 6;
constexpr std::int32_t kSteamCloudBase = 46;
constexpr std::int32_t kSteamCloudCount = 8;
constexpr std::int32_t kSteamSmallBase = 54;
constexpr std::int32_t kSteamSmallCount = 6;
constexpr std::int32_t kPoisonCloudBase = 60;
constexpr std::int32_t kPoisonCloudCount = 8;
constexpr std::int32_t kPoisonSmallBase = 68;
constexpr std::int32_t kPoisonSmallCount = 6;
constexpr std::int32_t kArcaneExplBase = 74;
constexpr std::int32_t kArcaneExplCount = 8;
constexpr std::int32_t kLifeHealBase = 82;
constexpr std::int32_t kLifeHealCount = 6;
constexpr std::int32_t kLightningBurstBase = 88;
constexpr std::int32_t kLightningBurstCount = 4;
constexpr std::int32_t kLightningHitVioletBase = 92;
constexpr std::int32_t kLightningHitVioletCount = 1;
constexpr std::int32_t kLightningHitArcaneBase = 93;
constexpr std::int32_t kLightningHitArcaneCount = 1;
constexpr std::int32_t kLightningSourceGlowBase = 94;
constexpr std::int32_t kLightningSourceGlowCount = 1;
constexpr std::int32_t kEarthBoulderSmallBase = 95;
constexpr std::int32_t kEarthBoulderSmallCount = 8;
constexpr std::int32_t kEarthBoulderMedBase = 103;
constexpr std::int32_t kEarthBoulderMedCount = 8;
constexpr std::int32_t kEarthBoulderBase = 111;
constexpr std::int32_t kEarthBoulderCount = 8;
constexpr std::int32_t kEarthBoulderHugeBase = 119;
constexpr std::int32_t kEarthBoulderHugeCount = 8;
constexpr std::int32_t kMagmaBoulderSmallBase = 127;
constexpr std::int32_t kMagmaBoulderSmallCount = 4;
constexpr std::int32_t kMagmaBoulderMedBase = 131;
constexpr std::int32_t kMagmaBoulderMedCount = 4;
constexpr std::int32_t kMagmaBoulderBase = 135;
constexpr std::int32_t kMagmaBoulderCount = 4;
constexpr std::int32_t kEarthDebrisSmallBase = 139;
constexpr std::int32_t kEarthDebrisSmallCount = 5;
constexpr std::int32_t kEarthDebrisBase = 144;
constexpr std::int32_t kEarthDebrisCount = 5;
constexpr std::int32_t kIceShardBase = 149;
constexpr std::int32_t kIceShardCount = 16;
constexpr std::int32_t kIceBoulderSmallBase = 165;
constexpr std::int32_t kIceBoulderSmallCount = 1;
constexpr std::int32_t kIceBoulderMedBase = 166;
constexpr std::int32_t kIceBoulderMedCount = 1;
constexpr std::int32_t kIceBoulderBase = 167;
constexpr std::int32_t kIceBoulderCount = 1;
constexpr std::int32_t kSparklesBase = 168;
constexpr std::int32_t kSparklesCount = 4;
constexpr std::int32_t kRainSplashBase = 172;
constexpr std::int32_t kRainSplashCount = 4;
constexpr std::int32_t kPortalBlueBase = 176;
constexpr std::int32_t kPortalBlueCount = 1;
constexpr std::int32_t kPortalOrangeBase = 177;
constexpr std::int32_t kPortalOrangeCount = 1;
constexpr std::int32_t kTornadoBase = 178;
constexpr std::int32_t kTornadoCount = 4;
constexpr std::int32_t kPushDustSmallBase = 182;
constexpr std::int32_t kPushDustSmallCount = 4;
constexpr std::int32_t kPushDustMedBase = 186;
constexpr std::int32_t kPushDustMedCount = 4;
constexpr std::int32_t kPushDustLargeBase = 190;
constexpr std::int32_t kPushDustLargeCount = 4;
constexpr std::int32_t kPushDustFadeBase = 194;
constexpr std::int32_t kPushDustFadeCount = 4;
constexpr std::int32_t kPushAirGustBase = 198;
constexpr std::int32_t kPushAirGustCount = 4;
constexpr std::int32_t kPushWindConeBase = 202;
constexpr std::int32_t kPushWindConeCount = 16;
constexpr FrameInfo kParticlesFrames[] = {
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {56, 56, 3},
    {56, 56, 3},
    {56, 56, 3},
    {56, 56, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {90, 90, 3},
    {90, 90, 3},
    {90, 90, 3},
    {90, 90, 3},
    {90, 90, 3},
    {90, 90, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {96, 96, 3},
    {54, 54, 3},
    {54, 54, 3},
    {54, 54, 3},
    {54, 54, 3},
    {54, 54, 3},
    {54, 54, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {92, 92, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {88, 88, 3},
    {72, 72, 3},
    {72, 72, 3},
    {72, 72, 3},
    {72, 72, 3},
    {72, 72, 3},
    {72, 72, 3},
    {42, 42, 3},
    {42, 42, 3},
    {42, 42, 3},
    {42, 42, 3},
    {58, 58, 3},
    {58, 58, 3},
    {48, 48, 3},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {18, 18, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {34, 34, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {54, 54, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {80, 80, 5},
    {22, 22, 5},
    {22, 22, 5},
    {22, 22, 5},
    {22, 22, 5},
    {40, 40, 5},
    {40, 40, 5},
    {40, 40, 5},
    {40, 40, 5},
    {68, 68, 5},
    {68, 68, 5},
    {68, 68, 5},
    {68, 68, 5},
    {28, 28, 5},
    {28, 28, 5},
    {28, 28, 5},
    {28, 28, 5},
    {28, 28, 5},
    {76, 76, 5},
    {76, 76, 5},
    {76, 76, 5},
    {76, 76, 5},
    {76, 76, 5},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {52, 52, 3},
    {20, 20, 5},
    {38, 38, 5},
    {66, 66, 5},
    {32, 32, 3},
    {32, 32, 3},
    {32, 32, 3},
    {32, 32, 3},
    {24, 16, 3},
    {24, 16, 3},
    {24, 16, 3},
    {24, 16, 3},
    {64, 80, 3},
    {64, 80, 3},
    {64, 96, 3},
    {64, 96, 3},
    {64, 96, 3},
    {64, 96, 3},
    {56, 56, 3},
    {56, 56, 3},
    {56, 56, 3},
    {56, 56, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {102, 102, 3},
    {102, 102, 3},
    {102, 102, 3},
    {102, 102, 3},
    {112, 112, 3},
    {112, 112, 3},
    {112, 112, 3},
    {112, 112, 3},
    {68, 68, 3},
    {68, 68, 3},
    {68, 68, 3},
    {68, 68, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
    {80, 80, 3},
};

constexpr char kWorldPath[] = "data\\global\\ui\\magicka\\vfx_world";
constexpr std::int32_t kWorldFrameCount = 60;
constexpr std::int32_t kDiscSmallBase = 0;
constexpr std::int32_t kDiscSmallCount = 8;
constexpr std::int32_t kDiscLargeBase = 8;
constexpr std::int32_t kDiscLargeCount = 8;
constexpr std::int32_t kShieldPersonalBase = 16;
constexpr std::int32_t kShieldPersonalCount = 2;
constexpr std::int32_t kShieldSphereBase = 18;
constexpr std::int32_t kShieldSphereCount = 2;
constexpr std::int32_t kShieldRuneBase = 20;
constexpr std::int32_t kShieldRuneCount = 4;
constexpr std::int32_t kWardRingShieldBase = 24;
constexpr std::int32_t kWardRingShieldCount = 1;
constexpr std::int32_t kWardRingFireBase = 25;
constexpr std::int32_t kWardRingFireCount = 1;
constexpr std::int32_t kWardRingColdBase = 26;
constexpr std::int32_t kWardRingColdCount = 1;
constexpr std::int32_t kWardRingLightningBase = 27;
constexpr std::int32_t kWardRingLightningCount = 1;
constexpr std::int32_t kWardRingLifeBase = 28;
constexpr std::int32_t kWardRingLifeCount = 1;
constexpr std::int32_t kWardRingArcaneBase = 29;
constexpr std::int32_t kWardRingArcaneCount = 1;
constexpr std::int32_t kStoneWallBase = 30;
constexpr std::int32_t kStoneWallCount = 3;
constexpr std::int32_t kIceWallBase = 33;
constexpr std::int32_t kIceWallCount = 3;
constexpr std::int32_t kArcaneMineBase = 36;
constexpr std::int32_t kArcaneMineCount = 2;
constexpr std::int32_t kLifeMineBase = 38;
constexpr std::int32_t kLifeMineCount = 2;
constexpr std::int32_t kGreasePuddleBase = 40;
constexpr std::int32_t kGreasePuddleCount = 1;
constexpr std::int32_t kVortexBase = 41;
constexpr std::int32_t kVortexCount = 8;
constexpr std::int32_t kPentagramBase = 49;
constexpr std::int32_t kPentagramCount = 1;
constexpr std::int32_t kPushRingBase = 50;
constexpr std::int32_t kPushRingCount = 8;
constexpr std::int32_t kSelfEarthArmorBase = 58;
constexpr std::int32_t kSelfEarthArmorCount = 1;
constexpr std::int32_t kSelfIceArmorBase = 59;
constexpr std::int32_t kSelfIceArmorCount = 1;
constexpr FrameInfo kWorldFrames[] = {
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {64, 36, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {128, 72, 3},
    {84, 76, 3},
    {84, 76, 3},
    {248, 180, 3},
    {248, 180, 3},
    {40, 40, 3},
    {40, 40, 3},
    {40, 40, 3},
    {40, 40, 3},
    {80, 44, 3},
    {80, 44, 3},
    {80, 44, 3},
    {80, 44, 3},
    {80, 44, 3},
    {80, 44, 3},
    {56, 68, 5},
    {56, 68, 5},
    {56, 68, 5},
    {56, 68, 5},
    {56, 68, 5},
    {56, 68, 5},
    {58, 34, 5},
    {58, 34, 5},
    {58, 34, 5},
    {58, 34, 5},
    {112, 64, 2},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {96, 56, 3},
    {112, 64, 3},
    {64, 34, 3},
    {90, 46, 3},
    {118, 60, 3},
    {146, 76, 3},
    {172, 90, 3},
    {198, 102, 3},
    {222, 114, 3},
    {244, 126, 3},
    {56, 56, 5},
    {56, 56, 3},
};

// 16 directions in 22.5 degree steps, 0 along +X.
inline int direction_index(float dx, float dy) {
    constexpr float kStep = 3.14159265358979323846f / 8.0f;
    int index = static_cast<int>(std::floor(std::atan2(dy, dx) / kStep + 0.5f));
    return ((index % 16) + 16) % 16;
}

}  // namespace magicka::vfx_sprites

#endif  // MAGICKA_SHARED_VFX_SPRITES_HPP
