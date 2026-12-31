import React, { useEffect } from 'react';
import {
  X,
  Thermometer,
  Mountain,
  Trees,
  Sprout,
  Pickaxe,
  ShieldAlert,
  ChevronLeft,
  ChevronRight,
  Compass,
} from 'lucide-react';

export default function BiomeModal({ biome, onClose, onPrev, onNext }) {
  useEffect(() => {
    const onKeyDown = (e) => {
      if (e.key === 'Escape') onClose();
      if (e.key === 'ArrowLeft') onPrev();
      if (e.key === 'ArrowRight') onNext();
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [onClose, onPrev, onNext]);

  if (!biome) return null;

  const minTemp = (biome.baseTempC - biome.diurnalAmpC).toFixed(1);
  const maxTemp = (biome.baseTempC + biome.diurnalAmpC).toFixed(1);

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/82 p-4 backdrop-blur-md"
      onClick={onClose}
    >
      <div
        className="relative max-h-[92vh] w-full max-w-4xl overflow-y-auto border border-white/20 bg-[#0b0c10] shadow-2xl"
        onClick={(e) => e.stopPropagation()}
      >
        {/* Full-bleed real in-game photograph */}
        <div className="relative aspect-[16/9] w-full overflow-hidden bg-zinc-950">
          <img
            src={biome.image}
            alt={`${biome.name} (${biome.nameTh})`}
            className="h-full w-full object-cover"
          />
          <div className="absolute inset-0 bg-gradient-to-t from-[#0b0c10] via-black/25 to-black/30" />

          {/* Top Controls */}
          <div className="absolute top-4 left-4 right-4 flex items-center justify-between">
            <span className="font-mono-tech border border-white/25 bg-black/75 px-3 py-1 text-[11px] tracking-widest text-white/90 uppercase backdrop-blur">
              IN-GAME CAPTURE · {biome.categoryLabel}
            </span>
            <div className="flex items-center gap-2">
              <button
                type="button"
                onClick={onPrev}
                className="flex h-9 w-9 items-center justify-center border border-white/25 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
                aria-label="ไบโอมก่อนหน้า"
              >
                <ChevronLeft className="h-4 w-4" />
              </button>
              <button
                type="button"
                onClick={onNext}
                className="flex h-9 w-9 items-center justify-center border border-white/25 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
                aria-label="ไบโอมถัดไป"
              >
                <ChevronRight className="h-4 w-4" />
              </button>
              <button
                type="button"
                onClick={onClose}
                className="flex h-9 w-9 items-center justify-center border border-white/25 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
                aria-label="ปิดหน้าต่าง"
              >
                <X className="h-4 w-4" />
              </button>
            </div>
          </div>

          {/* Bottom Title Overlay */}
          <div className="absolute bottom-5 left-6 right-6">
            <div className="flex flex-wrap items-end justify-between gap-4">
              <div>
                <p className="font-mono-tech text-xs tracking-[0.22em] text-zinc-300 uppercase">
                  BIOME FIELD RECORD
                </p>
                <h2 className="font-display mt-1 text-3xl font-bold tracking-tight text-white sm:text-4xl">
                  {biome.name}
                  <span className="ml-3 text-xl font-normal text-zinc-300">
                    {biome.nameTh}
                  </span>
                </h2>
              </div>
              <span className="font-mono-tech border border-white/25 bg-black/70 px-3 py-1.5 text-xs text-white/90">
                {biome.climateTag}
              </span>
            </div>
          </div>
        </div>

        {/* Body */}
        <div className="space-y-6 p-6 sm:p-8">
          <p className="text-base leading-relaxed text-zinc-300">{biome.summary}</p>

          {/* Telemetry strip */}
          <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Thermometer className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">อุณหภูมิเฉลี่ย / ช่วงวัน-คืน</span>
              </div>
              <p className="font-mono-tech mt-2 text-lg font-semibold text-white">
                {biome.baseTempC}°C
                <span className="ml-2 text-xs font-normal text-zinc-400">
                  ({minTemp}°C ถึง {maxTemp}°C)
                </span>
              </p>
            </div>

            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Mountain className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">ระดับความสูงภูมิประเทศ</span>
              </div>
              <p className="font-mono-tech mt-2 text-lg font-semibold text-white">
                {biome.elevation}
              </p>
            </div>

            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Compass className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">รหัสไบโอมในเอนจิน</span>
              </div>
              <p className="font-mono-tech mt-2 text-lg font-semibold text-white uppercase">
                {biome.id}
              </p>
            </div>
          </div>

          {/* 4-column taxonomy */}
          <div className="grid grid-cols-1 gap-4 sm:grid-cols-2">
            <div className="border border-white/12 bg-white/[0.02] p-4">
              <h3 className="flex items-center gap-2 text-sm font-semibold text-white">
                <Pickaxe className="h-4 w-4 text-zinc-300" />
                บล็อกหลักและชั้นหิน
              </h3>
              <div className="mt-3 flex flex-wrap gap-2">
                {biome.blocks.map((b) => (
                  <span
                    key={b}
                    className="font-mono-tech border border-white/15 bg-black/50 px-2.5 py-1 text-xs text-zinc-200"
                  >
                    {b}
                  </span>
                ))}
              </div>
            </div>

            <div className="border border-white/12 bg-white/[0.02] p-4">
              <h3 className="flex items-center gap-2 text-sm font-semibold text-white">
                <Trees className="h-4 w-4 text-zinc-300" />
                พันธุ์ไม้ประจำถิ่น
              </h3>
              <div className="mt-3 flex flex-wrap gap-2">
                {biome.trees.map((t) => (
                  <span
                    key={t}
                    className="border border-white/15 bg-black/50 px-2.5 py-1 text-xs text-zinc-200"
                  >
                    {t}
                  </span>
                ))}
              </div>
            </div>

            <div className="border border-white/12 bg-white/[0.02] p-4">
              <h3 className="flex items-center gap-2 text-sm font-semibold text-white">
                <Sprout className="h-4 w-4 text-zinc-300" />
                พืชพรรณและระบบนิเวศ
              </h3>
              <ul className="mt-2.5 space-y-1 text-sm text-zinc-300">
                {biome.flora.map((f) => (
                  <li key={f} className="flex items-center gap-2">
                    <span className="h-1 w-1 rounded-full bg-white/60" />
                    {f}
                  </li>
                ))}
              </ul>
            </div>

            <div className="border border-white/12 bg-white/[0.02] p-4">
              <h3 className="flex items-center gap-2 text-sm font-semibold text-white">
                <Pickaxe className="h-4 w-4 text-zinc-300" />
                ทรัพยากรสำคัญ
              </h3>
              <div className="mt-3 flex flex-wrap gap-2">
                {biome.resources.map((r) => (
                  <span
                    key={r}
                    className="border border-white/20 bg-white/[0.06] px-2.5 py-1 text-xs text-white"
                  >
                    {r}
                  </span>
                ))}
              </div>
            </div>
          </div>

          {/* Survival Field Note */}
          <div className="flex items-start gap-3 border border-white/20 bg-white/[0.04] p-4">
            <ShieldAlert className="mt-0.5 h-5 w-5 shrink-0 text-white" />
            <div>
              <p className="font-mono-tech text-xs tracking-wider text-zinc-400 uppercase">
                SURVIVAL FIELD NOTE
              </p>
              <p className="mt-1 text-sm leading-relaxed text-zinc-200">{biome.survivalTip}</p>
            </div>
          </div>
        </div>
      </div>
    </div>
  );
}
