import React, { useMemo, useState } from 'react';
import {
  Compass,
  Globe2,
  Skull,
  PawPrint,
  Trees,
  Flame,
  Search,
  Thermometer,
  Mountain,
  Swords,
  Shield,
  BookOpen,
  ArrowUpRight,
  Layers,
  Terminal,
  Sparkles,
  Camera,
  Fish,
  Feather,
  Box,
  Sprout,
} from 'lucide-react';
import {
  BIOMES,
  BIOME_CATEGORIES,
  MONSTERS,
  MELEE_WEAPONS,
  FISH_SPECIES,
  BIRD_SPECIES,
  WILDLIFE,
  TREES,
  SURVIVAL_SYSTEMS,
} from './data/wikiData';
import {
  FLORA_SUMMARY,
  FLORA_CATEGORIES,
  TERRESTRIAL_FLORA,
} from './data/floraData';
import BiomeModal from './components/BiomeModal';
import FishModal from './components/FishModal';

const NAV_TABS = [
  { id: 'overview', label: 'ภาพรวมโลก', icon: Compass },
  { id: 'biomes', label: 'ไบโอมทั้งหมด (36)', icon: Globe2 },
  { id: 'monsters', label: 'มอนสเตอร์ & การต่อสู้', icon: Skull },
  { id: 'wildlife', label: 'สัตว์ป่า & พืชพรรณ', icon: PawPrint },
  { id: 'survival', label: 'คู่มือเอาชีวิตรอด', icon: Flame },
];

export default function App() {
  const [activeTab, setActiveTab] = useState('overview');
  const [biomeCategory, setBiomeCategory] = useState('all');
  const [fishFilter, setFishFilter] = useState('all');
  const [birdFilter, setBirdFilter] = useState('all');
  const [floraFilter, setFloraFilter] = useState('all');
  const [floraSearch, setFloraSearch] = useState('');
  const [searchQuery, setSearchQuery] = useState('');
  const [selectedBiomeId, setSelectedBiomeId] = useState(null);
  const [selectedFishId, setSelectedFishId] = useState(null);

  const normalizedQuery = searchQuery.trim().toLowerCase();

  const filteredBiomes = useMemo(() => {
    return BIOMES.filter((b) => {
      if (biomeCategory !== 'all' && b.category !== biomeCategory) return false;
      if (!normalizedQuery) return true;
      return (
        b.name.toLowerCase().includes(normalizedQuery) ||
        b.nameTh.toLowerCase().includes(normalizedQuery) ||
        b.summary.toLowerCase().includes(normalizedQuery) ||
        b.blocks.some((bl) => bl.toLowerCase().includes(normalizedQuery)) ||
        b.trees.some((t) => t.toLowerCase().includes(normalizedQuery))
      );
    });
  }, [biomeCategory, normalizedQuery]);

  const filteredMonsters = useMemo(() => {
    if (!normalizedQuery) return MONSTERS;
    return MONSTERS.filter(
      (m) =>
        m.name.toLowerCase().includes(normalizedQuery) ||
        m.nameTh.toLowerCase().includes(normalizedQuery) ||
        m.weapons.some((w) => w.toLowerCase().includes(normalizedQuery)) ||
        m.combatBehaviors.some((c) => c.toLowerCase().includes(normalizedQuery))
    );
  }, [normalizedQuery]);

  const filteredWildlife = useMemo(() => {
    if (!normalizedQuery) return WILDLIFE;
    return WILDLIFE.filter(
      (w) =>
        w.name.toLowerCase().includes(normalizedQuery) ||
        w.nameTh.toLowerCase().includes(normalizedQuery) ||
        w.description.toLowerCase().includes(normalizedQuery) ||
        w.habitats.some((h) => h.toLowerCase().includes(normalizedQuery))
    );
  }, [normalizedQuery]);

  const filteredFish = useMemo(() => {
    return FISH_SPECIES.filter((f) => {
      if (fishFilter !== 'all' && f.waterType !== fishFilter) return false;
      if (!normalizedQuery) return true;
      return (
        f.name.toLowerCase().includes(normalizedQuery) ||
        f.nameTh.toLowerCase().includes(normalizedQuery) ||
        f.behavior.toLowerCase().includes(normalizedQuery) ||
        f.habitats.some((h) => h.toLowerCase().includes(normalizedQuery))
      );
    });
  }, [fishFilter, normalizedQuery]);

  const selectedBiomeIndex = useMemo(
    () => BIOMES.findIndex((b) => b.id === selectedBiomeId),
    [selectedBiomeId]
  );
  const selectedBiome = selectedBiomeIndex >= 0 ? BIOMES[selectedBiomeIndex] : null;

  const openBiomeByIndex = (idx) => {
    const wrapped = (idx + BIOMES.length) % BIOMES.length;
    setSelectedBiomeId(BIOMES[wrapped].id);
  };

  const filteredBirds = useMemo(() => {
    return BIRD_SPECIES.filter((b) => {
      if (birdFilter !== 'all' && b.guild !== birdFilter) return false;
      if (!normalizedQuery) return true;
      return (
        b.name.toLowerCase().includes(normalizedQuery) ||
        b.nameTh.toLowerCase().includes(normalizedQuery) ||
        b.behavior.toLowerCase().includes(normalizedQuery) ||
        b.habitats.some((h) => h.toLowerCase().includes(normalizedQuery))
      );
    });
  }, [birdFilter, normalizedQuery]);

  const filteredFlora = useMemo(() => {
    const q = (floraSearch.trim() || normalizedQuery).toLowerCase();
    return TERRESTRIAL_FLORA.filter((p) => {
      if (floraFilter === 'tier2' && p.tier !== 2) return false;
      else if (floraFilter === 'edible' && !(p.forageable && p.foodRestore > 0)) return false;
      else if (floraFilter === 'glow' && !p.glow) return false;
      else if (floraFilter === 'herb' && p.category !== 'herb' && p.category !== 'broadleaf' && p.category !== 'rosette') return false;
      else if (floraFilter === 'shrub' && p.category !== 'shrub' && p.category !== 'agave') return false;
      else if (
        floraFilter !== 'all' &&
        floraFilter !== 'tier2' &&
        floraFilter !== 'edible' &&
        floraFilter !== 'glow' &&
        floraFilter !== 'herb' &&
        floraFilter !== 'shrub' &&
        p.category !== floraFilter
      ) {
        return false;
      }
      if (!q) return true;
      return (
        p.name.toLowerCase().includes(q) ||
        p.nameTh.toLowerCase().includes(q) ||
        p.categoryTh.toLowerCase().includes(q) ||
        p.biomes.some((b) => b.toLowerCase().includes(q))
      );
    });
  }, [floraFilter, floraSearch, normalizedQuery]);

  const allCreatureModels = useMemo(() => [...FISH_SPECIES, ...BIRD_SPECIES], []);

  const selectedFishIndex = useMemo(
    () => allCreatureModels.findIndex((f) => f.id === selectedFishId),
    [allCreatureModels, selectedFishId]
  );
  const selectedFish = selectedFishIndex >= 0 ? allCreatureModels[selectedFishIndex] : null;

  const openFishByIndex = (idx) => {
    const wrapped = (idx + allCreatureModels.length) % allCreatureModels.length;
    setSelectedFishId(allCreatureModels[wrapped].id);
  };

  const handleGlobalSearchChange = (val) => {
    setSearchQuery(val);
    if (val.trim() && activeTab === 'overview') {
      setActiveTab('biomes');
    }
  };

  return (
    <div className="min-h-screen bg-[#090a0d] text-zinc-100">
      {/* Top Sticky Monochrome Navigation Bar (Matching In-Game Theme) */}
      <header className="sticky top-0 z-40 border-b border-white/14 bg-[#08090c]/88 backdrop-blur-xl">
        <div className="mx-auto flex max-w-7xl flex-wrap items-center justify-between gap-4 px-4 py-3.5 sm:px-6 lg:px-8">
          <button
            type="button"
            onClick={() => {
              setActiveTab('overview');
              setSearchQuery('');
            }}
            className="flex items-center gap-3 text-left transition hover:opacity-90"
          >
            <div className="flex h-9 w-9 items-center justify-center border border-white/30 bg-white/[0.06]">
              <BookOpen className="h-4 w-4 text-white" />
            </div>
            <div>
              <div className="font-display flex items-center gap-2 text-sm font-bold tracking-[0.14em] text-white uppercase">
                VOXEL ENGINE WIKI
                <span className="font-mono-tech border border-white/20 px-1.5 py-0.5 text-[10px] font-medium text-zinc-300">
                  C++20 / VK 1.3 + GL 4.6
                </span>
              </div>
              <p className="text-[11px] text-zinc-400">
                สารานุกรมไบโอม มอนสเตอร์ สัตว์ป่า และระบบเอาชีวิตรอด
              </p>
            </div>
          </button>

          {/* Search input */}
          <div className="relative w-full sm:w-72 md:w-80">
            <Search className="pointer-events-none absolute top-1/2 left-3 h-4 w-4 -translate-y-1/2 text-zinc-400" />
            <input
              type="text"
              value={searchQuery}
              onChange={(e) => handleGlobalSearchChange(e.target.value)}
              placeholder="ค้นหาไบโอม, บล็อก, ต้นไม้, มอนสเตอร์..."
              className="w-full border border-white/18 bg-black/70 py-2 pr-3 pl-9 text-sm text-white placeholder-zinc-500 outline-none transition focus:border-white/55"
            />
          </div>
        </div>

        {/* Section Tabs */}
        <nav className="border-t border-white/10 bg-black/45">
          <div className="mx-auto flex max-w-7xl items-center gap-1 overflow-x-auto px-4 sm:px-6 lg:px-8">
            {NAV_TABS.map((tab) => {
              const Icon = tab.icon;
              const isActive = activeTab === tab.id;
              return (
                <button
                  key={tab.id}
                  type="button"
                  onClick={() => setActiveTab(tab.id)}
                  className={`flex shrink-0 items-center gap-2 border-b-2 px-4 py-3 text-sm font-medium transition ${
                    isActive
                      ? 'border-white text-white'
                      : 'border-transparent text-zinc-400 hover:border-white/30 hover:text-zinc-200'
                  }`}
                >
                  <Icon className="h-4 w-4" />
                  <span>{tab.label}</span>
                </button>
              );
            })}
          </div>
        </nav>
      </header>

      {/* Main Content */}
      <main className="mx-auto max-w-7xl px-4 py-8 sm:px-6 lg:px-8">
        {/* ================= OVERVIEW TAB ================= */}
        {activeTab === 'overview' && (
          <div className="space-y-12">
            {/* Hero Panoramic In-Game Vista */}
            <section className="relative overflow-hidden border border-white/18 bg-zinc-950">
              <div className="relative aspect-[21/9] min-h-[340px] w-full">
                <img
                  src="/images/biomes/hero-world.jpg"
                  alt="Voxel Engine Open World Panoramic Capture"
                  className="h-full w-full object-cover"
                />
                <div className="absolute inset-0 bg-gradient-to-t from-[#090a0d] via-[#090a0d]/45 to-black/25" />
                <div className="absolute inset-0 bg-gradient-to-r from-[#090a0d]/90 via-[#090a0d]/35 to-transparent" />

                <div className="absolute inset-0 flex flex-col justify-end p-6 sm:p-10 lg:p-12">
                  <div className="max-w-2xl space-y-4">
                    <div className="inline-flex items-center gap-2 border border-white/25 bg-black/70 px-3 py-1 backdrop-blur">
                      <Camera className="h-3.5 w-3.5 text-white" />
                      <span className="font-mono-tech text-[11px] tracking-[0.18em] text-zinc-200 uppercase">
                        100% REAL IN-GAME ENGINE SCREENSHOTS
                      </span>
                    </div>
                    <h1 className="font-display text-3xl font-bold tracking-tight text-white sm:text-5xl">
                      สารานุกรมโลก Voxel Open-World
                    </h1>
                    <p className="text-sm leading-relaxed text-zinc-300 sm:text-base">
                      สำรวจฐานข้อมูลจริงจากเอนจินเกม C++20 / Vulkan 1.3 &amp; OpenGL 4.6 — ครบทั้ง 36 ไบโอมโลกจริงพร้อมภาพถ่ายใหม่ล่าสุดจากในเกม
                      ระบบมอนสเตอร์และการต่อสู้ประชิดแบบ Melee FSM แผนที่ระบบนิเวศสัตว์ป่า พันธุ์ไม้ 14 ชนิด และคู่มือเอาชีวิตรอด
                    </p>
                    <div className="flex flex-wrap gap-3 pt-1">
                      <button
                        type="button"
                        onClick={() => setActiveTab('biomes')}
                        className="inline-flex items-center gap-2 border border-white bg-white px-5 py-2.5 text-sm font-semibold text-black transition hover:bg-zinc-200"
                      >
                        <Globe2 className="h-4 w-4" />
                        ชมภาพถ่ายทั้ง 36 ไบโอม
                      </button>
                      <button
                        type="button"
                        onClick={() => setActiveTab('monsters')}
                        className="inline-flex items-center gap-2 border border-white/30 bg-black/65 px-5 py-2.5 text-sm font-medium text-white backdrop-blur transition hover:border-white hover:bg-white/10"
                      >
                        <Skull className="h-4 w-4" />
                        ข้อมูลมอนสเตอร์ & การต่อสู้
                      </button>
                    </div>
                  </div>
                </div>
              </div>

              {/* Engine Telemetry Stats Strip */}
              <div className="grid grid-cols-2 divide-x divide-y divide-white/10 border-t border-white/14 bg-black/80 sm:grid-cols-4 sm:divide-y-0">
                {[
                  { label: 'BIOMES PHOTOGRAPHED', value: '36', sub: 'ทะเล · ป่าดงดิบ · ขั้วโลก · ภูเขาไฟ' },
                  { label: 'BOTANICAL FLORA', value: `${FLORA_SUMMARY.grandTotal}`, sub: `${FLORA_SUMMARY.terrestrialTotal} พืชบก (48 โมเดล 3D) + ${FLORA_SUMMARY.aquaticTotal} พืชน้ำ` },
                  { label: 'PROCEDURAL TREES', value: '14', sub: 'Space Colonization + Pipe Model' },
                  { label: 'WILDLIFE & COMBAT', value: '36+', sub: 'ปลา 24 · นก 12 · Melee 8-State' },
                ].map((stat) => (
                  <div key={stat.label} className="p-4 sm:p-5">
                    <p className="font-mono-tech text-[10px] tracking-[0.18em] text-zinc-400">
                      {stat.label}
                    </p>
                    <p className="font-display mt-1 text-2xl font-bold text-white">{stat.value}</p>
                    <p className="mt-0.5 text-xs text-zinc-400">{stat.sub}</p>
                  </div>
                ))}
              </div>
            </section>

            {/* Featured Biomes Preview */}
            <section className="space-y-5">
              <div className="flex flex-wrap items-end justify-between gap-4">
                <div>
                  <p className="font-mono-tech text-xs tracking-[0.2em] text-zinc-400 uppercase">
                    BIOME PHOTO ATLAS
                  </p>
                  <h2 className="font-display mt-1 text-2xl font-bold text-white">
                    ไฮไลต์ภาพถ่ายจากในเกม
                  </h2>
                </div>
                <button
                  type="button"
                  onClick={() => setActiveTab('biomes')}
                  className="font-mono-tech inline-flex items-center gap-1.5 text-xs text-zinc-300 transition hover:text-white"
                >
                  ดูไบโอมทั้งหมด 36 แห่ง
                  <ArrowUpRight className="h-4 w-4" />
                </button>
              </div>

              <div className="grid grid-cols-1 gap-5 sm:grid-cols-2 lg:grid-cols-3">
                {['cherry-blossom-grove', 'tropical-rainforest', 'coral-reef', 'glacier-ice-sheet', 'volcanic-wasteland', 'karst-peaks']
                  .map((id) => BIOMES.find((b) => b.id === id))
                  .filter(Boolean)
                  .map((biome) => (
                    <button
                      key={biome.id}
                      type="button"
                      onClick={() => setSelectedBiomeId(biome.id)}
                      className="hud-card group overflow-hidden text-left"
                    >
                      <div className="relative aspect-[16/10] w-full overflow-hidden bg-zinc-950">
                        <img
                          src={biome.image}
                          alt={biome.name}
                          loading="lazy"
                          className="h-full w-full object-cover transition duration-500 group-hover:scale-105"
                        />
                        <div className="absolute inset-0 bg-gradient-to-t from-black/85 via-black/15 to-transparent" />
                        <span className="font-mono-tech absolute top-3 left-3 border border-white/20 bg-black/70 px-2.5 py-0.5 text-[10px] text-zinc-200">
                          {biome.baseTempC}°C
                        </span>
                        <div className="absolute right-3 bottom-3 left-3">
                          <h3 className="font-display text-lg font-bold text-white">
                            {biome.name}
                          </h3>
                          <p className="text-xs text-zinc-300">{biome.nameTh}</p>
                        </div>
                      </div>
                    </button>
                  ))}
              </div>
            </section>

            {/* Quick Portal Cards */}
            <section className="grid grid-cols-1 gap-5 md:grid-cols-3">
              <div
                onClick={() => setActiveTab('monsters')}
                className="hud-card cursor-pointer p-6"
              >
                <div className="flex items-center justify-between">
                  <Skull className="h-6 w-6 text-white" />
                  <span className="font-mono-tech border border-emerald-400/40 bg-emerald-500/15 px-2 py-0.5 text-[10px] text-emerald-300">
                    LIVE + ROADMAP
                  </span>
                </div>
                <h3 className="font-display mt-4 text-xl font-bold text-white">
                  มอนสเตอร์ & Melee Combat
                </h3>
                <p className="mt-2 text-sm leading-relaxed text-zinc-400">
                  ข้อมูล Skeleton Warrior (HP 260) พร้อมภาพถ่ายโมเดลจริง ตารางอาวุธ 4 ชนิด ระบบ Parry, Guard Break และ Wall Clank ในอุโมงค์แคบ
                </p>
              </div>

              <div
                onClick={() => setActiveTab('wildlife')}
                className="hud-card cursor-pointer p-6"
              >
                <div className="flex items-center justify-between">
                  <PawPrint className="h-6 w-6 text-white" />
                  <span className="font-mono-tech border border-white/20 bg-white/[0.05] px-2 py-0.5 text-[10px] text-zinc-300">
                    ECOSYSTEM
                  </span>
                </div>
                <h3 className="font-display mt-4 text-xl font-bold text-white">
                  ปลา 24 · นก 12 · พืชพรรณ {FLORA_SUMMARY.grandTotal} ชนิด
                </h3>
                <p className="mt-2 text-sm leading-relaxed text-zinc-400">
                  ชมและหมุนดูโมเดล 3D จริงของปลา 24 ชนิด นก 12 ชนิด สารานุกรมพืชโลกจริง {FLORA_SUMMARY.terrestrialTotal} ชนิด (รวม {FLORA_SUMMARY.tier2Count} โมเดล 3D เก็บกินได้ [F]) พืชน้ำ 40 ชนิด และพันธุ์ไม้ 14 ชนิด
                </p>
              </div>

              <div
                onClick={() => setActiveTab('survival')}
                className="hud-card cursor-pointer p-6"
              >
                <div className="flex items-center justify-between">
                  <Flame className="h-6 w-6 text-white" />
                  <span className="font-mono-tech border border-white/20 bg-white/[0.05] px-2 py-0.5 text-[10px] text-zinc-300">
                    FIELD GUIDE
                  </span>
                </div>
                <h3 className="font-display mt-4 text-xl font-bold text-white">
                  คู่มือเอาชีวิตรอด & การสร้าง
                </h3>
                <p className="mt-2 text-sm leading-relaxed text-zinc-400">
                  วิธีปั่นไม้จุดไฟ ต่อไฟคบเพลิง แกะรอยแร่ทองแดงผิวดิน การดำน้ำ 3 มิติ และการวางบล็อกครึ่งระดับ +0.5m บน Slab
                </p>
              </div>
            </section>
          </div>
        )}

        {/* ================= BIOMES TAB (ALL 36 BIOMES) ================= */}
        {activeTab === 'biomes' && (
          <div className="space-y-6">
            <div className="flex flex-col justify-between gap-4 border-b border-white/12 pb-6 md:flex-row md:items-end">
              <div>
                <p className="font-mono-tech text-xs tracking-[0.2em] text-zinc-400 uppercase">
                  WORLD BIOME ATLAS · 36 IN-GAME PHOTOGRAPHS
                </p>
                <h1 className="font-display mt-1 text-3xl font-bold text-white">
                  ไบโอมทั้งหมดในโลกเกม
                </h1>
                <p className="mt-2 max-w-2xl text-sm text-zinc-400">
                  ทุกภาพถ่ายถูกเรนเดอร์จริงจากเอนจินเกมด้วยระบบแสงอุณหภูมิ ชลศาสตร์แม่น้ำ และต้นไม้ Space Colonization — คลิกที่การ์ดเพื่อดูข้อมูลเชิงลึกและภาพขนาดเต็ม
                </p>
              </div>

              {/* Category Filter Pills */}
              <div className="flex flex-wrap gap-2">
                {BIOME_CATEGORIES.map((cat) => {
                  const active = biomeCategory === cat.id;
                  return (
                    <button
                      key={cat.id}
                      type="button"
                      onClick={() => setBiomeCategory(cat.id)}
                      className={`border px-3.5 py-1.5 text-xs font-medium transition ${
                        active
                          ? 'border-white bg-white text-black'
                          : 'border-white/18 bg-black/60 text-zinc-300 hover:border-white/45 hover:text-white'
                      }`}
                    >
                      {cat.label}
                    </button>
                  );
                })}
              </div>
            </div>

            {filteredBiomes.length === 0 ? (
              <div className="border border-white/12 bg-white/[0.02] p-12 text-center text-zinc-400">
                ไม่พบไบโอมที่ตรงกับคำค้นหา "{searchQuery}"
              </div>
            ) : (
              <div className="grid grid-cols-1 gap-6 md:grid-cols-2 xl:grid-cols-3">
                {filteredBiomes.map((biome) => (
                  <article
                    key={biome.id}
                    onClick={() => setSelectedBiomeId(biome.id)}
                    className="hud-card group flex cursor-pointer flex-col overflow-hidden"
                  >
                    <div className="relative aspect-[16/9] w-full overflow-hidden bg-zinc-950">
                      <img
                        src={biome.image}
                        alt={`${biome.name} (${biome.nameTh})`}
                        loading="lazy"
                        className="h-full w-full object-cover transition duration-500 group-hover:scale-105"
                      />
                      <div className="absolute inset-0 bg-gradient-to-t from-[#0b0c10] via-black/15 to-transparent" />
                      <div className="absolute top-3 left-3 right-3 flex items-center justify-between gap-2">
                        <span className="font-mono-tech border border-white/20 bg-black/75 px-2.5 py-0.5 text-[10px] text-zinc-200 backdrop-blur">
                          {biome.categoryLabel}
                        </span>
                        <span className="font-mono-tech flex items-center gap-1 border border-white/20 bg-black/75 px-2 py-0.5 text-[10px] text-white backdrop-blur">
                          <Thermometer className="h-3 w-3" />
                          {biome.baseTempC}°C
                        </span>
                      </div>
                      <div className="absolute right-4 bottom-3 left-4 flex items-end justify-between">
                        <div>
                          <h2 className="font-display text-xl font-bold text-white">
                            {biome.name}
                          </h2>
                          <p className="text-xs text-zinc-300">{biome.nameTh}</p>
                        </div>
                        <span className="flex h-7 w-7 items-center justify-center border border-white/25 bg-black/70 text-white transition group-hover:border-white group-hover:bg-white group-hover:text-black">
                          <ArrowUpRight className="h-3.5 w-3.5" />
                        </span>
                      </div>
                    </div>

                    <div className="flex flex-1 flex-col justify-between space-y-4 p-5">
                      <p className="line-clamp-3 text-sm leading-relaxed text-zinc-300">
                        {biome.summary}
                      </p>

                      <div className="space-y-3 border-t border-white/10 pt-3">
                        <div className="flex items-center justify-between text-xs text-zinc-400">
                          <span className="flex items-center gap-1.5">
                            <Mountain className="h-3.5 w-3.5" />
                            ความสูง: <strong className="text-zinc-200">{biome.elevation}</strong>
                          </span>
                          <span className="font-mono-tech text-[11px] text-zinc-300">
                            {biome.climateTag}
                          </span>
                        </div>
                        <div className="flex flex-wrap gap-1.5">
                          {biome.blocks.slice(0, 4).map((bl) => (
                            <span
                              key={bl}
                              className="font-mono-tech border border-white/12 bg-white/[0.03] px-2 py-0.5 text-[10px] text-zinc-300"
                            >
                              {bl}
                            </span>
                          ))}
                        </div>
                      </div>
                    </div>
                  </article>
                ))}
              </div>
            )}
          </div>
        )}

        {/* ================= MONSTERS & COMBAT TAB ================= */}
        {activeTab === 'monsters' && (
          <div className="space-y-10">
            <div className="border-b border-white/12 pb-6">
              <p className="font-mono-tech text-xs tracking-[0.2em] text-zinc-400 uppercase">
                BESTIARY & MELEE FSM COMBAT
              </p>
              <h1 className="font-display mt-1 text-3xl font-bold text-white">
                มอนสเตอร์และระบบการต่อสู้ประชิด
              </h1>
              <p className="mt-2 max-w-3xl text-sm text-zinc-400">
                รายละเอียดศัตรูภายในเกมพร้อมพฤติกรรม AI, ระบบ Telegraph Flash สำหรับการ Parry, และตารางค่าพลังอาวุธประชิดจริงจาก{' '}
                <code className="font-mono-tech text-zinc-200">assets/config/melee_weapons.json</code>
              </p>
            </div>

            {/* Monsters List */}
            <div className="space-y-6">
              {filteredMonsters.map((mob) => (
                <article
                  key={mob.id}
                  className="hud-card grid grid-cols-1 overflow-hidden lg:grid-cols-12"
                >
                  <div className="relative aspect-[16/10] bg-zinc-950 lg:col-span-5 lg:aspect-auto">
                    <img
                      src={mob.image}
                      alt={mob.name}
                      className="h-full w-full object-cover"
                    />
                    <div className="absolute inset-0 bg-gradient-to-t from-black/75 via-transparent to-black/25" />
                    <span
                      className={`font-mono-tech absolute top-4 left-4 border px-2.5 py-1 text-[10px] font-semibold tracking-wider uppercase backdrop-blur ${
                        mob.statusTone === 'live'
                          ? 'border-emerald-400/50 bg-emerald-950/80 text-emerald-300'
                          : 'border-amber-400/40 bg-amber-950/80 text-amber-200'
                      }`}
                    >
                      {mob.status}
                    </span>
                    <div className="absolute bottom-4 left-4 right-4 flex items-end justify-between">
                      <div>
                        <h2 className="font-display text-2xl font-bold text-white">{mob.name}</h2>
                        <p className="text-sm text-zinc-300">{mob.nameTh}</p>
                      </div>
                      <div className="font-mono-tech border border-white/25 bg-black/75 px-3 py-1 text-xs text-white">
                        HP {mob.hp}
                      </div>
                    </div>
                  </div>

                  <div className="space-y-5 p-6 lg:col-span-7">
                    <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
                      <div className="border border-white/12 bg-white/[0.02] p-3">
                        <p className="font-mono-tech text-[10px] text-zinc-400 uppercase">ประเภท</p>
                        <p className="mt-1 text-xs font-medium text-white">{mob.tier}</p>
                      </div>
                      <div className="border border-white/12 bg-white/[0.02] p-3">
                        <p className="font-mono-tech text-[10px] text-zinc-400 uppercase">อาวุธที่ใช้</p>
                        <p className="mt-1 text-xs font-medium text-white">{mob.weapons.join(' / ')}</p>
                      </div>
                      <div className="border border-white/12 bg-white/[0.02] p-3">
                        <p className="font-mono-tech text-[10px] text-zinc-400 uppercase">การป้องกัน</p>
                        <p className="mt-1 text-xs font-medium text-white">{mob.shield}</p>
                      </div>
                    </div>

                    <div>
                      <h3 className="flex items-center gap-2 text-sm font-semibold text-white">
                        <Swords className="h-4 w-4 text-zinc-300" />
                        พฤติกรรมการต่อสู้และกลไกในเอนจิน
                      </h3>
                      <ul className="mt-2.5 space-y-2 text-sm text-zinc-300">
                        {mob.combatBehaviors.map((beh, idx) => (
                          <li key={idx} className="flex items-start gap-2.5">
                            <span className="mt-2 h-1.5 w-1.5 shrink-0 rounded-full bg-white/70" />
                            <span>{beh}</span>
                          </li>
                        ))}
                      </ul>
                    </div>

                    <div className="flex flex-wrap items-center justify-between gap-3 border-t border-white/10 pt-4 text-xs">
                      <div className="text-zinc-400">
                        ถิ่นที่พบ: <span className="text-zinc-200">{mob.habitats.join(', ')}</span>
                      </div>
                      <div className="font-mono-tech flex items-center gap-2 border border-white/18 bg-black/70 px-3 py-1.5 text-zinc-200">
                        <Terminal className="h-3.5 w-3.5 text-zinc-400" />
                        <span>{mob.consoleCmd}</span>
                      </div>
                    </div>
                  </div>
                </article>
              ))}
            </div>

            {/* Melee Weapon Stats Table */}
            <section className="space-y-4">
              <div className="flex items-center gap-2">
                <Shield className="h-5 w-5 text-white" />
                <h2 className="font-display text-2xl font-bold text-white">
                  ตารางอาวุธประชิด & Defense Resolver
                </h2>
              </div>
              <p className="text-sm text-zinc-400">
                ควบคุมด้วย 3 ปุ่มตายตัว: <strong className="text-white">LMB</strong> (กดปล่อย = Slash ฟันขวาง / กดค้าง = ชาร์จฟันหนัก),{' '}
                <strong className="text-white">MMB (คลิกกลาง)</strong> = Stab แทงตรงไม่ติด Wall Clank,{' '}
                <strong className="text-white">RMB</strong> = ตั้งการ์ด Block / กดจังหวะแสงสีทองเพื่อ Parry
              </p>

              <div className="overflow-x-auto border border-white/14 bg-black/50">
                <table className="w-full text-left text-sm">
                  <thead className="font-mono-tech border-b border-white/14 bg-white/[0.04] text-[11px] text-zinc-300 uppercase">
                    <tr>
                      <th className="px-4 py-3">อาวุธ</th>
                      <th className="px-4 py-3">ยุค</th>
                      <th className="px-4 py-3">Weight / Guard Tier</th>
                      <th className="px-4 py-3">Slash Damage</th>
                      <th className="px-4 py-3">Stab (No Clank)</th>
                      <th className="px-4 py-3">Parry Window</th>
                      <th className="px-4 py-3">จุดเด่น</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-white/10 text-zinc-300">
                    {MELEE_WEAPONS.map((w) => (
                      <tr key={w.id} className="transition hover:bg-white/[0.03]">
                        <td className="px-4 py-3.5">
                          <div className="font-semibold text-white">{w.name}</div>
                          <div className="text-xs text-zinc-400">{w.nameTh}</div>
                        </td>
                        <td className="px-4 py-3.5 text-xs">{w.era}</td>
                        <td className="font-mono-tech px-4 py-3.5 text-xs text-white">
                          W-{w.weightTier} / G-{w.guardTier}
                        </td>
                        <td className="font-mono-tech px-4 py-3.5 text-xs text-white">
                          {w.slashDmg}
                        </td>
                        <td className="font-mono-tech px-4 py-3.5 text-xs text-zinc-200">
                          {w.stabDmg}
                        </td>
                        <td className="font-mono-tech px-4 py-3.5 text-xs text-emerald-300">
                          {w.parryWindow}
                        </td>
                        <td className="px-4 py-3.5 text-xs text-zinc-400">{w.note}</td>
                      </tr>
                    ))}
                  </tbody>
                </table>
              </div>
            </section>
          </div>
        )}

        {/* ================= WILDLIFE & FLORA TAB ================= */}
        {activeTab === 'wildlife' && (
          <div className="space-y-12">
            {/* 12 Live Freshwater & Saltwater Fish Species */}
            <section className="space-y-6">
              <div className="flex flex-col justify-between gap-4 border-b border-white/12 pb-6 md:flex-row md:items-end">
                <div>
                  <p className="font-mono-tech text-xs tracking-[0.2em] text-emerald-300 uppercase">
                    LIVE IN-GAME · 24 SPECIES · 9 BLOCKBENCH ARCHETYPES
                  </p>
                  <h1 className="font-display mt-1 flex items-center gap-2.5 text-3xl font-bold text-white">
                    <Fish className="h-7 w-7 text-white" />
                    ปลาน้ำจืดและปลาน้ำเค็ม (24 ชนิด)
                  </h1>
                  <p className="mt-2 max-w-3xl text-sm text-zinc-400">
                    ว่ายน้ำเป็นฝูงด้วยระบบ Boids + แยกโซนความลึกทะเลตั้งแต่แนวปะการังน้ำตื้นถึงปลาน้ำลึกเรืองแสง + หันหัวทวนกระแสน้ำจริง — ขับเคลื่อนด้วย GPU Sinusoidal Spine-Wag & Ray Wing-Flap Shader
                  </p>
                </div>
                <div className="flex flex-wrap gap-2">
                  {[
                    { id: 'all', label: 'ทั้งหมด (24)' },
                    { id: 'freshwater', label: 'น้ำจืด (8)' },
                    { id: 'saltwater', label: 'น้ำเค็ม (16)' },
                  ].map((opt) => (
                    <button
                      key={opt.id}
                      type="button"
                      onClick={() => setFishFilter(opt.id)}
                      className={`border px-3.5 py-1.5 text-xs font-medium transition ${
                        fishFilter === opt.id
                          ? 'border-white bg-white text-black'
                          : 'border-white/18 bg-black/60 text-zinc-300 hover:border-white/45 hover:text-white'
                      }`}
                    >
                      {opt.label}
                    </button>
                  ))}
                </div>
              </div>

              <div className="grid grid-cols-1 gap-5 sm:grid-cols-2 lg:grid-cols-3">
                {filteredFish.map((fish) => (
                  <article
                    key={fish.id}
                    onClick={() => setSelectedFishId(fish.id)}
                    className="hud-card group flex cursor-pointer flex-col justify-between overflow-hidden"
                  >
                    <div>
                      <div className="relative aspect-[16/10] w-full overflow-hidden bg-zinc-950">
                        <img
                          src={fish.image}
                          alt={`${fish.name} (${fish.nameTh})`}
                          loading="lazy"
                          className="h-full w-full object-cover transition duration-500 group-hover:scale-105"
                        />
                        <div className="absolute inset-0 bg-gradient-to-t from-[#0b0c10] via-black/15 to-transparent" />

                        <div className="absolute top-3 right-3 left-3 flex items-center justify-between gap-2">
                          <span
                            className={`font-mono-tech border px-2 py-0.5 text-[10px] uppercase backdrop-blur ${
                              fish.waterType === 'freshwater'
                                ? 'border-emerald-400/45 bg-emerald-950/75 text-emerald-200'
                                : 'border-sky-400/45 bg-sky-950/75 text-sky-200'
                            }`}
                          >
                            {fish.waterLabel} · LIVE
                          </span>
                          <span className="font-mono-tech inline-flex items-center gap-1 border border-white/25 bg-black/75 px-2 py-0.5 text-[10px] text-white backdrop-blur transition group-hover:border-white group-hover:bg-white group-hover:text-black">
                            <Box className="h-3 w-3" />
                            ดูโมเดล 3D
                          </span>
                        </div>

                        <div className="absolute right-4 bottom-2.5 left-4 flex items-end justify-between gap-2">
                          <div>
                            <h2 className="font-display text-lg font-bold text-white">
                              {fish.name}
                            </h2>
                            <p className="text-xs text-zinc-300">{fish.nameTh}</p>
                          </div>
                          <span className="font-mono-tech border border-white/15 bg-black/70 px-2 py-0.5 text-[10px] text-zinc-200">
                            {fish.sizeTier}
                          </span>
                        </div>
                      </div>

                      <div className="space-y-3 p-4">
                        <div className="flex items-center justify-between text-[11px]">
                          <span className="font-mono-tech text-zinc-500">{fish.archetype}</span>
                          <span className="font-mono-tech text-zinc-400">
                            ฝูง {fish.schoolSize}
                          </span>
                        </div>
                        <p className="text-sm leading-relaxed text-zinc-300">{fish.behavior}</p>
                      </div>
                    </div>

                    <div className="flex flex-wrap gap-1.5 border-t border-white/10 px-4 py-3">
                      {fish.habitats.map((h) => (
                        <span
                          key={h}
                          className="font-mono-tech border border-white/12 bg-white/[0.03] px-2 py-0.5 text-[10px] text-zinc-300"
                        >
                          {h}
                        </span>
                      ))}
                    </div>
                  </article>
                ))}
              </div>
            </section>

            {/* 12 Live Multi-Biome Bird Species */}
            <section className="space-y-6">
              <div className="flex flex-col justify-between gap-4 border-b border-white/12 pb-6 md:flex-row md:items-end">
                <div>
                  <p className="font-mono-tech text-xs tracking-[0.2em] text-amber-300 uppercase">
                    LIVE IN-GAME · 12 SPECIES · 6 BLOCKBENCH ARCHETYPES · 8-STATE AI
                  </p>
                  <h2 className="font-display mt-1 flex items-center gap-2.5 text-3xl font-bold text-white">
                    <Feather className="h-7 w-7 text-white" />
                    นกป่า ทะเล และนกกลางคืน (12 ชนิด)
                  </h2>
                  <p className="mt-2 max-w-3xl text-sm text-zinc-400">
                    เกาะบนต้นไม้จริง (สับต้นไม้แล้วแตกรังบินหนี!), ลงกระโดดจิกพื้นหญ้า, เป็ดลอยว่ายบนผิวน้ำ, นกอินทรี/อัลบาทรอสร่อนรับลมเทอร์มอลแบบเอียงปีก และนกฮูกตื่นออกบินเฉพาะตอนกลางคืน
                  </p>
                </div>
                <div className="flex flex-wrap gap-2">
                  {[
                    { id: 'all', label: 'ทั้งหมด (12)' },
                    { id: 'woodland', label: 'ป่า & ทุ่ง (4)' },
                    { id: 'raptor', label: 'นักล่า & ผา (3)' },
                    { id: 'water', label: 'ทะเล & น้ำ (4)' },
                    { id: 'nocturnal', label: 'กลางคืน (1)' },
                  ].map((opt) => (
                    <button
                      key={opt.id}
                      type="button"
                      onClick={() => setBirdFilter(opt.id)}
                      className={`border px-3.5 py-1.5 text-xs font-medium transition ${
                        birdFilter === opt.id
                          ? 'border-white bg-white text-black'
                          : 'border-white/15 bg-white/[0.04] text-zinc-300 hover:border-white/35 hover:text-white'
                      }`}
                    >
                      {opt.label}
                    </button>
                  ))}
                </div>
              </div>

              <div className="grid grid-cols-1 gap-5 sm:grid-cols-2 lg:grid-cols-3">
                {filteredBirds.map((bird) => (
                  <article
                    key={bird.id}
                    onClick={() => setSelectedFishId(bird.id)}
                    className="hud-card group flex cursor-pointer flex-col justify-between overflow-hidden"
                  >
                    <div>
                      <div className="relative aspect-[16/10] w-full overflow-hidden bg-zinc-950">
                        <img
                          src={bird.image}
                          alt={`${bird.name} (${bird.nameTh})`}
                          loading="lazy"
                          className="h-full w-full object-cover transition duration-500 group-hover:scale-105"
                        />
                        <div className="absolute inset-0 bg-gradient-to-t from-[#0b0c10] via-black/15 to-transparent" />

                        <div className="absolute top-3 right-3 left-3 flex items-center justify-between gap-2">
                          <span
                            className={`font-mono-tech border px-2 py-0.5 text-[10px] uppercase backdrop-blur ${
                              bird.guild === 'nocturnal'
                                ? 'border-amber-400/55 bg-amber-950/75 text-amber-200'
                                : bird.guild === 'water'
                                  ? 'border-sky-400/45 bg-sky-950/75 text-sky-200'
                                  : 'border-emerald-400/45 bg-emerald-950/75 text-emerald-200'
                            }`}
                          >
                            {bird.waterLabel}
                          </span>
                          <span className="font-mono-tech inline-flex items-center gap-1 border border-white/25 bg-black/75 px-2 py-0.5 text-[10px] text-white backdrop-blur transition group-hover:border-white group-hover:bg-white group-hover:text-black">
                            <Box className="h-3 w-3" />
                            ดูโมเดล 3D
                          </span>
                        </div>

                        <div className="absolute right-4 bottom-2.5 left-4 flex items-end justify-between gap-2">
                          <div>
                            <h3 className="font-display text-lg font-bold text-white">
                              {bird.name}
                            </h3>
                            <p className="text-xs text-zinc-300">{bird.nameTh}</p>
                          </div>
                          <span className="font-mono-tech border border-white/15 bg-black/70 px-2 py-0.5 text-[10px] text-zinc-200">
                            {bird.sizeTier}
                          </span>
                        </div>
                      </div>

                      <div className="space-y-3 p-4">
                        <div className="flex items-center justify-between text-[11px]">
                          <span className="font-mono-tech text-zinc-500">{bird.archetype}</span>
                          <span className="font-mono-tech text-zinc-400">
                            ฝูง {bird.schoolSize}
                          </span>
                        </div>
                        <p className="text-sm leading-relaxed text-zinc-300">{bird.behavior}</p>
                      </div>
                    </div>

                    <div className="flex flex-wrap gap-1.5 border-t border-white/10 px-4 py-3">
                      {bird.habitats.map((h) => (
                        <span
                          key={h}
                          className="font-mono-tech border border-white/12 bg-white/[0.03] px-2 py-0.5 text-[10px] text-zinc-300"
                        >
                          {h}
                        </span>
                      ))}
                    </div>
                  </article>
                ))}
              </div>
            </section>

            {/* Wildlife Roadmap Section */}
            <section className="space-y-6">
              <div className="border-b border-white/12 pb-5">
                <p className="font-mono-tech text-xs tracking-[0.2em] text-zinc-400 uppercase">
                  LAND FAUNA ROADMAP
                </p>
                <h2 className="font-display mt-1 text-2xl font-bold text-white">
                  สัตว์ป่าบนบก (แผนพัฒนาถัดไป)
                </h2>
              </div>

              <div className="grid grid-cols-1 gap-6 md:grid-cols-2">
                {filteredWildlife.map((animal) => (
                  <article key={animal.id} className="hud-card overflow-hidden">
                    <div className="relative aspect-[16/9] bg-zinc-950">
                      <img
                        src={animal.image}
                        alt={animal.name}
                        loading="lazy"
                        className="h-full w-full object-cover"
                      />
                      <div className="absolute inset-0 bg-gradient-to-t from-[#0b0c10] via-black/25 to-transparent" />
                      <span className="font-mono-tech absolute top-3 left-3 border border-amber-400/40 bg-amber-950/80 px-2.5 py-0.5 text-[10px] text-amber-200 backdrop-blur">
                        {animal.status} · HABITAT PREVIEW
                      </span>
                      <div className="absolute right-4 bottom-3 left-4">
                        <h2 className="font-display text-xl font-bold text-white">
                          {animal.name}
                          <span className="ml-2 text-sm font-normal text-zinc-300">
                            ({animal.nameTh})
                          </span>
                        </h2>
                        <p className="text-xs text-zinc-400">{animal.temperament}</p>
                      </div>
                    </div>
                    <div className="space-y-4 p-5">
                      <p className="text-sm leading-relaxed text-zinc-300">{animal.description}</p>
                      <div className="flex flex-wrap gap-1.5 border-t border-white/10 pt-3">
                        {animal.habitats.map((h) => (
                          <span
                            key={h}
                            className="font-mono-tech border border-white/15 bg-white/[0.04] px-2.5 py-0.5 text-[11px] text-zinc-200"
                          >
                            {h}
                          </span>
                        ))}
                      </div>
                    </div>
                  </article>
                ))}
              </div>
            </section>

            {/* 14 Procedural Tree Species (LIVE IN-GAME) */}
            <section className="space-y-5">
              <div className="flex flex-wrap items-center justify-between gap-3">
                <div>
                  <p className="font-mono-tech text-xs tracking-[0.2em] text-emerald-300 uppercase">
                    LIVE IN-GAME · 14 SPECIES
                  </p>
                  <h2 className="font-display mt-1 flex items-center gap-2 text-2xl font-bold text-white">
                    <Trees className="h-6 w-6 text-white" />
                    พันธุ์ไม้ทั้ง 14 ชนิด (Space Colonization)
                  </h2>
                </div>
                <span className="font-mono-tech border border-white/18 bg-black/60 px-3 py-1 text-xs text-zinc-300">
                  ตัด 3–5 ทีด้วยขวาน 2 มือ → ล้มพร้อมดรอปท่อนไม้ตามชนิด
                </span>
              </div>

                <div className="grid grid-cols-1 gap-4 sm:grid-cols-2 lg:grid-cols-5">
                {TREES.map((tree) => (
                  <div
                    key={tree.name}
                    className="border border-white/12 bg-white/[0.025] p-4 transition hover:border-white/30"
                  >
                    <div className="flex items-baseline justify-between gap-2">
                      <h3 className="font-display text-base font-bold text-white">{tree.name}</h3>
                      <span className="text-xs text-zinc-400">{tree.nameTh}</span>
                    </div>
                    <p className="mt-2 text-xs leading-relaxed text-zinc-300">{tree.note}</p>
                    <div className="mt-3 space-y-1 border-t border-white/10 pt-2.5 text-[11px] text-zinc-400">
                      <div>
                        ผลผลิตไม้: <span className="text-white">{tree.woodYield}</span>
                      </div>
                      <div className="line-clamp-2">พบใน: {tree.biomes}</div>
                    </div>
                  </div>
                ))}
              </div>
            </section>

            {/* 134+ Real-World Terrestrial Botanical Encyclopedia (174 Total w/ Aquatic Flora!) */}
            <section className="space-y-6">
              <div className="flex flex-col justify-between gap-4 border-b border-white/12 pb-6 lg:flex-row lg:items-end">
                <div>
                  <p className="font-mono-tech text-xs tracking-[0.2em] text-emerald-300 uppercase">
                    LIVE IN-GAME · {FLORA_SUMMARY.terrestrialTotal} TERRESTRIAL + {FLORA_SUMMARY.aquaticTotal} AQUATIC = {FLORA_SUMMARY.grandTotal} SPECIES
                  </p>
                  <h2 className="font-display mt-1 flex items-center gap-2.5 text-3xl font-bold text-white">
                    <Sprout className="h-7 w-7 text-white" />
                    สารานุกรมพืชพรรณโลกจริง ({FLORA_SUMMARY.terrestrialTotal} ชนิดพืชบก)
                  </h2>
                  <p className="mt-2 max-w-3xl text-sm text-zinc-400">
                    แยกเป็น Tier 1 ({FLORA_SUMMARY.tier1Count} ชนิดผ่าน 96-layer Texture2DArray) และ Tier 2 ({FLORA_SUMMARY.tier2Count} ชนิดจาก 8 โมเดล 3D Blockbench ที่แกว่งตามลมได้) — เล็งดูชื่อสายพันธุ์จริงบน Target Inspector, กด [F] เก็บเบอร์รี่/เห็ดป่า/พืชป่ากินได้ {FLORA_SUMMARY.edibleCount} ชนิด และพบเห็ดเรืองแสงกลางคืน {FLORA_SUMMARY.bioluminescentCount} ชนิด
                  </p>
                </div>
                <div className="relative w-full lg:w-72">
                  <Search className="pointer-events-none absolute top-1/2 left-3 h-4 w-4 -translate-y-1/2 text-zinc-400" />
                  <input
                    type="text"
                    value={floraSearch}
                    onChange={(e) => setFloraSearch(e.target.value)}
                    placeholder="ค้นหาชื่อพืช หรือไบโอม..."
                    className="w-full border border-white/18 bg-black/70 py-2 pr-3 pl-9 text-xs text-white placeholder-zinc-500 transition focus:border-white focus:outline-none"
                  />
                </div>
              </div>

              <div className="flex flex-wrap gap-2">
                {FLORA_CATEGORIES.map((cat) => (
                  <button
                    key={cat.id}
                    type="button"
                    onClick={() => setFloraFilter(cat.id)}
                    className={`border px-3 py-1.5 text-xs font-medium transition ${
                      floraFilter === cat.id
                        ? 'border-white bg-white text-black'
                        : 'border-white/15 bg-black/60 text-zinc-300 hover:border-white/40 hover:text-white'
                    }`}
                  >
                    {cat.label}
                  </button>
                ))}
              </div>

              <div className="flex items-center justify-between text-xs text-zinc-400">
                <span className="font-mono-tech">
                  SHOWING {filteredFlora.length} / {TERRESTRIAL_FLORA.length} TERRESTRIAL SPECIES
                </span>
                <span className="font-mono-tech text-zinc-500">
                  CONSOLE: /flora_stats · FORAGE: [F]
                </span>
              </div>

              <div className="grid grid-cols-1 gap-3 sm:grid-cols-2 lg:grid-cols-3 xl:grid-cols-4">
                {filteredFlora.map((plant) => (
                  <article
                    key={plant.id}
                    className="flex flex-col justify-between border border-white/12 bg-white/[0.025] p-3.5 transition hover:border-white/30 hover:bg-white/[0.04]"
                  >
                    <div>
                      <div className="flex items-start justify-between gap-2">
                        <div className="flex items-center gap-2">
                          <span
                            className="inline-block h-2.5 w-2.5 shrink-0 border border-white/35"
                            style={{ backgroundColor: plant.color }}
                          />
                          <h3 className="font-display text-sm font-bold text-white leading-tight">
                            {plant.name}
                          </h3>
                        </div>
                        <span
                          className={`font-mono-tech shrink-0 border px-1.5 py-0.5 text-[9px] uppercase ${
                            plant.tier === 2
                              ? 'border-emerald-400/45 bg-emerald-950/60 text-emerald-200'
                              : 'border-white/18 bg-black/60 text-zinc-300'
                          }`}
                        >
                          {plant.tier === 2 ? '3D' : 'CARD'}
                        </span>
                      </div>
                      <p className="mt-1 text-xs text-zinc-300">{plant.nameTh}</p>

                      <div className="mt-2.5 flex flex-wrap gap-1.5">
                        <span className="font-mono-tech border border-white/12 bg-black/50 px-1.5 py-0.5 text-[10px] text-zinc-400">
                          {plant.categoryTh}
                        </span>
                        <span className="font-mono-tech border border-white/12 bg-black/50 px-1.5 py-0.5 text-[10px] text-zinc-400">
                          {plant.heightRange}
                        </span>
                        {plant.forageable && plant.foodRestore > 0 && (
                          <span className="font-mono-tech border border-amber-400/40 bg-amber-950/60 px-1.5 py-0.5 text-[10px] text-amber-200">
                            [F] +{plant.foodRestore} HUNGER
                          </span>
                        )}
                        {plant.glow && (
                          <span className="font-mono-tech inline-flex items-center gap-1 border border-cyan-400/45 bg-cyan-950/60 px-1.5 py-0.5 text-[10px] text-cyan-200">
                            <Sparkles className="h-2.5 w-2.5" />
                            GLOW
                          </span>
                        )}
                      </div>
                    </div>

                    <div className="mt-3 flex flex-wrap gap-1 border-t border-white/10 pt-2">
                      {plant.biomes.map((b) => (
                        <span
                          key={b}
                          className="font-mono-tech border border-white/10 bg-white/[0.03] px-1.5 py-0.5 text-[9px] text-zinc-300"
                        >
                          {b}
                        </span>
                      ))}
                    </div>
                  </article>
                ))}
              </div>
            </section>
          </div>
        )}

        {/* ================= SURVIVAL & SYSTEMS TAB ================= */}
        {activeTab === 'survival' && (
          <div className="space-y-8">
            <div className="border-b border-white/12 pb-6">
              <p className="font-mono-tech text-xs tracking-[0.2em] text-zinc-400 uppercase">
                SURVIVAL MECHANICS & WORLD ENGINE
              </p>
              <h1 className="font-display mt-1 text-3xl font-bold text-white">
                คู่มือเอาชีวิตรอดและระบบหลักของเกม
              </h1>
              <p className="mt-2 max-w-3xl text-sm text-zinc-400">
                สรุปกลไกสำคัญทั้งหมดที่ทำงานจริงในเอนจินปัจจุบัน ตั้งแต่การก่อไฟด้วยมือ การหาแร่ทองแดง ท่าทางเคลื่อนไหว ไปจนถึงการสร้างบ้านยุคกลางบน Slab
              </p>
            </div>

            <div className="grid grid-cols-1 gap-6 md:grid-cols-2">
              {SURVIVAL_SYSTEMS.map((sys) => (
                <section key={sys.title} className="hud-card space-y-4 p-6">
                  <div className="flex items-center justify-between gap-3">
                    <span className="font-mono-tech border border-white/20 bg-white/[0.06] px-2.5 py-0.5 text-[10px] tracking-widest text-zinc-200 uppercase">
                      {sys.badge}
                    </span>
                    <Sparkles className="h-4 w-4 text-zinc-400" />
                  </div>
                  <h2 className="font-display text-xl font-bold text-white">{sys.title}</h2>
                  <ul className="space-y-2.5 text-sm leading-relaxed text-zinc-300">
                    {sys.points.map((pt, idx) => (
                      <li key={idx} className="flex items-start gap-2.5">
                        <span className="mt-2 h-1.5 w-1.5 shrink-0 rounded-full bg-white/75" />
                        <span>{pt}</span>
                      </li>
                    ))}
                  </ul>
                </section>
              ))}
            </div>

            {/* Keybinds Quick Reference */}
            <section className="border border-white/14 bg-black/60 p-6">
              <div className="flex items-center gap-2">
                <Layers className="h-5 w-5 text-white" />
                <h2 className="font-display text-xl font-bold text-white">
                  ปุ่มควบคุมหลักในเกม (Controls Quick Reference)
                </h2>
              </div>
              <div className="mt-4 grid grid-cols-1 gap-3 sm:grid-cols-2 lg:grid-cols-4">
                {[
                  ['Shift (ค้าง)', 'ย่องเบา + กันตกขอบ (Edge-Guard) / ดำน้ำลง'],
                  ['Ctrl (ค้าง)', 'วิ่งสปรินต์ / ว่ายน้ำพุ่งตัว'],
                  ['X / Z (สลับ)', 'นั่งย่อ (1.28m) / นอนคลานมุดช่อง 1 บล็อก (0.62m)'],
                  ['Space', 'กระโดด / ปีนขอบสูง 1.5–2 บล็อก / ลอยขึ้นผิวน้ำ'],
                  ['F', 'เก็บหิน กิ่งไม้ ท่อนไม้ หรือแร่ผิวดินเข้ากระเป๋า'],
                  ['E', 'เปิดหน้าต่าง Inventory & Hold-to-Craft (โหมด Survival)'],
                  ['LMB / MMB / RMB', 'ฟัน-ชาร์จ / แทง Stab / ตั้งการ์ด-Parry-วางบล็อก'],
                  ['F5 / F1 / /', 'สลับมุมมอง FPS-TPS / ซ่อน HUD / เปิด Console'],
                ].map(([key, desc]) => (
                  <div key={key} className="border border-white/10 bg-white/[0.02] p-3.5">
                    <div className="font-mono-tech text-xs font-semibold text-white">{key}</div>
                    <div className="mt-1 text-xs text-zinc-400">{desc}</div>
                  </div>
                ))}
              </div>
            </section>
          </div>
        )}
      </main>

      {/* Footer */}
      <footer className="mt-16 border-t border-white/12 bg-black/70">
        <div className="mx-auto flex max-w-7xl flex-col items-center justify-between gap-3 px-4 py-6 text-xs text-zinc-500 sm:flex-row sm:px-6 lg:px-8">
          <div className="font-mono-tech tracking-wider uppercase">
            VOXEL ENGINE WIKI · REACT + TAILWIND CSS
          </div>
          <div>
            ภาพถ่ายไบโอม มอนสเตอร์ และปลาทั้งหมดบันทึกตรงจากเอนจินเกมด้วย{' '}
            <code className="font-mono-tech text-zinc-300">--capture-wiki-shots</code> &{' '}
            <code className="font-mono-tech text-zinc-300">--capture-fish-shots</code>
          </div>
        </div>
      </footer>

      {/* Fullscreen Biome Field-Guide Modal */}
      <BiomeModal
        biome={selectedBiome}
        onClose={() => setSelectedBiomeId(null)}
        onPrev={() => openBiomeByIndex(selectedBiomeIndex - 1)}
        onNext={() => openBiomeByIndex(selectedBiomeIndex + 1)}
      />

      {/* Interactive 3D Fish Model & Studio Photo Modal */}
      <FishModal
        fish={selectedFish}
        onClose={() => setSelectedFishId(null)}
        onPrev={() => openFishByIndex(selectedFishIndex - 1)}
        onNext={() => openFishByIndex(selectedFishIndex + 1)}
      />
    </div>
  );
}
