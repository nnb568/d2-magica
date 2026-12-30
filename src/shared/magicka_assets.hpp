#pragma once

#ifndef MAGICKA_SHARED_MAGICKA_ASSETS_HPP
#define MAGICKA_SHARED_MAGICKA_ASSETS_HPP

#include <cstdint>

namespace magicka::assets {

// Missile rows patched into data/global/excel/Missiles.txt.
constexpr std::int32_t kMissileFirebolt = 685;
constexpr std::int32_t kMissileSprayFire = 686;
constexpr std::int32_t kMissileLightning = 687;
constexpr std::int32_t kMissileArcane = 688;
constexpr std::int32_t kMissileIce = 689;
constexpr std::int32_t kMissileEarth = 690;
constexpr std::int32_t kMissileSprayCold = 691;
constexpr std::int32_t kMissileSprayWater = 692;
constexpr std::int32_t kMissileSpraySteam = 693;
constexpr std::int32_t kMissileNovaLightning = 694;
constexpr std::int32_t kMissileNovaCold = 695;
constexpr std::int32_t kMissileNovaFire = 696;
constexpr std::int32_t kMissileNovaLife = 697;
constexpr std::int32_t kMissileWallFire = 698;
constexpr std::int32_t kMissileMeteor = 699;
constexpr std::int32_t kMissileBlizzard = 700;
constexpr std::int32_t kMissileTornado = 701;
constexpr std::int32_t kMissileNovaPoison = 702;
constexpr std::int32_t kMissileSpark = 703;

// Sound rows patched into data/global/excel/Sounds.txt. Unknown
// sounds fall back to 0, which D2 treats as no sound.
constexpr std::int32_t kSfxUiWater = 4944;
constexpr std::int32_t kSfxUiLife = 4932;
constexpr std::int32_t kSfxUiShield = 4940;
constexpr std::int32_t kSfxUiCold = 4920;
constexpr std::int32_t kSfxUiLightning = 4936;
constexpr std::int32_t kSfxUiArcane = 4916;
constexpr std::int32_t kSfxUiEarth = 4924;
constexpr std::int32_t kSfxUiFire = 4928;
constexpr std::int32_t kSfxWaterDrip = 4908;
constexpr std::int32_t kSfxWaterSelf = 4911;
constexpr std::int32_t kSfxWaterSpray = 4914;
constexpr std::int32_t kSfxWaterSprayStart = 4915;
constexpr std::int32_t kSfxWaterArea = 4900;
constexpr std::int32_t kSfxSteamSelf = 4897;
constexpr std::int32_t kSfxSteamSpray = 4898;
constexpr std::int32_t kSfxSteamSprayStart = 4899;
constexpr std::int32_t kSfxSteamArea = 4888;
constexpr std::int32_t kSfxFireSelf = 4802;
constexpr std::int32_t kSfxFireSpray = 4805;
constexpr std::int32_t kSfxFireSprayStart = 4806;
constexpr std::int32_t kSfxFireArea = 4789;
constexpr std::int32_t kSfxFireBlast = 4795;
constexpr std::int32_t kSfxFireOnFire = 4800;
constexpr std::int32_t kSfxColdSelf = 4765;
constexpr std::int32_t kSfxColdSpray = 4769;
constexpr std::int32_t kSfxColdSprayStart = 4770;
constexpr std::int32_t kSfxColdArea = 4756;
constexpr std::int32_t kSfxIceFrozen = 4818;
constexpr std::int32_t kSfxIceForce = 4817;
constexpr std::int32_t kSfxIceArea = 4809;
constexpr std::int32_t kSfxIceProjectile = 4820;
constexpr std::int32_t kSfxEarthForce = 4782;
constexpr std::int32_t kSfxEarthArea = 4771;
constexpr std::int32_t kSfxEarthBlast = 4778;
constexpr std::int32_t kSfxLightningSelf = 4847;
constexpr std::int32_t kSfxLightningBeam = 4842;
constexpr std::int32_t kSfxLightningArea = 4839;
constexpr std::int32_t kSfxLightningHit = 4843;
constexpr std::int32_t kSfxArcaneRay = 4742;
constexpr std::int32_t kSfxArcaneRayStart = 4743;
constexpr std::int32_t kSfxArcaneArea = 4734;
constexpr std::int32_t kSfxArcaneSelf = 4748;
constexpr std::int32_t kSfxLifeRay = 4828;
constexpr std::int32_t kSfxLifeRayStart = 4829;
constexpr std::int32_t kSfxLifeArea = 4823;
constexpr std::int32_t kSfxLifeSelf = 4834;
constexpr std::int32_t kSfxShield = 4877;
constexpr std::int32_t kSfxShieldSelf = 4879;
constexpr std::int32_t kSfxShieldEarth = 4882;
constexpr std::int32_t kSfxShieldIce = 4884;
constexpr std::int32_t kSfxShieldFire = 4883;
constexpr std::int32_t kSfxShieldCold = 4881;
constexpr std::int32_t kSfxShieldLightning = 4885;
constexpr std::int32_t kSfxShieldWater = 4887;
constexpr std::int32_t kSfxShieldSteam = 4886;
constexpr std::int32_t kSfxPushForce = 4872;
constexpr std::int32_t kSfxPushArea = 4871;
constexpr std::int32_t kSfxPrecharge = 4870;
constexpr std::int32_t kSfxChargeLoop = 4868;
constexpr std::int32_t kSfxMagickRain = 4714;
constexpr std::int32_t kSfxMagickThunderbolt = 4726;
constexpr std::int32_t kSfxMagickThunderstorm = 4727;
constexpr std::int32_t kSfxMagickHaste = 4708;
constexpr std::int32_t kSfxMagickTeleport = 4724;
constexpr std::int32_t kSfxMagickNullify = 4713;
constexpr std::int32_t kSfxMagickBlizzard = 4699;
constexpr std::int32_t kSfxMagickGrease = 4707;
constexpr std::int32_t kSfxMagickConflagration = 4701;
constexpr std::int32_t kSfxMagickMeteor = 4710;
constexpr std::int32_t kSfxMagickTornado = 4730;
constexpr std::int32_t kSfxMagickVortex = 4732;
constexpr std::int32_t kSfxMagickFear = 4706;
constexpr std::int32_t kSfxMagickInvisibility = 4709;
constexpr std::int32_t kSfxMagickFail = 4704;

// State row patched into data/global/excel/States.txt.
constexpr std::int32_t kStateEnemyStoneArmor = 185;

} // namespace magicka::assets

#endif // MAGICKA_SHARED_MAGICKA_ASSETS_HPP
