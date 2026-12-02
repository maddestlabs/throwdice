#pragma once
// TabletopEngine lightweight shim: card & background modules only need Suit/Rank/TableThemeId types.
#include "solengine/solitaire_types.hpp"

namespace solengine {

struct SolitaireBoard {
    static const char* themeName(TableThemeId theme) noexcept {
        switch (theme) {
            case TableThemeId::PastelTan:     return "Pastel Tan";
            case TableThemeId::EmeraldLawn:   return "Emerald Lawn";
            case TableThemeId::HopsackTweed:  return "Hopsack Tweed";
            case TableThemeId::DenimChambray: return "Denim Chambray";
            case TableThemeId::StripedJersey: return "Striped Jersey";
            case TableThemeId::SunkenSanctum: return "Sunken Sanctum";
            case TableThemeId::PerilousShores:return "Perilous Shores";
            case TableThemeId::PebbledCowhide:return "Pebbled Cowhide";
            case TableThemeId::LeatherNubuck: return "Leather Nubuck";
            case TableThemeId::PaintedWood:   return "Painted Wood";
            case TableThemeId::PixelDungeon:  return "Pixel Dungeon";
            case TableThemeId::PixelWater:    return "Pixel Water";
            default:                          return "Tabletop";
        }
    }
};

} // namespace solengine
