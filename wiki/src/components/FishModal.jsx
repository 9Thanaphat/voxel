import React, { useEffect, useRef, useState } from 'react';
import {
  X,
  ChevronLeft,
  ChevronRight,
  RotateCcw,
  Play,
  Pause,
  Box,
  Camera,
  Waves,
  Ruler,
  Users,
  ZoomIn,
  ZoomOut,
  Move3d,
} from 'lucide-react';

const PX_TO_METERS = 1.0 / 16.0;

function degToRad(d) {
  return (d * Math.PI) / 180.0;
}

/** Matches BbModel.cpp eulerZyxMat (Rz * Ry * Rx) for a 3D vector. */
function rotateEulerZyx(v, deg) {
  let [x, y, z] = v;
  const rx = degToRad(deg[0] || 0);
  const ry = degToRad(deg[1] || 0);
  const rz = degToRad(deg[2] || 0);

  if (Math.abs(rx) > 1e-5) {
    const c = Math.cos(rx);
    const s = Math.sin(rx);
    const ny = y * c - z * s;
    const nz = y * s + z * c;
    y = ny;
    z = nz;
  }
  if (Math.abs(ry) > 1e-5) {
    const c = Math.cos(ry);
    const s = Math.sin(ry);
    const nx = x * c + z * s;
    const nz = -x * s + z * c;
    x = nx;
    z = nz;
  }
  if (Math.abs(rz) > 1e-5) {
    const c = Math.cos(rz);
    const s = Math.sin(rz);
    const nx = x * c - y * s;
    const ny = x * s + y * c;
    x = nx;
    y = ny;
  }
  return [x, y, z];
}

function normalize3(v) {
  const len = Math.hypot(v[0], v[1], v[2]) || 1.0;
  return [v[0] / len, v[1] / len, v[2] / len];
}

/** Parses Blockbench 5.0 .bbmodel JSON into indexed triangles matching BbModel.cpp 1:1. */
function buildBbmodelGeometry(bb) {
  const texW = bb?.resolution?.width || 32;
  const texH = bb?.resolution?.height || 32;
  const elements = Array.isArray(bb?.elements) ? bb.elements : [];

  const positions = [];
  const normals = [];
  const uvs = [];
  const indices = [];

  let minX = Infinity, minY = Infinity, minZ = Infinity;
  let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;

  for (const el of elements) {
    if (!el || !el.from || !el.to || !el.faces) continue;
    const inflate = Number(el.inflate || 0);
    const fx = (el.from[0] - inflate) * PX_TO_METERS;
    const fy = (el.from[1] - inflate) * PX_TO_METERS;
    const fz = (el.from[2] - inflate) * PX_TO_METERS;
    const tx = (el.to[0] + inflate) * PX_TO_METERS;
    const ty = (el.to[1] + inflate) * PX_TO_METERS;
    const tz = (el.to[2] + inflate) * PX_TO_METERS;
    const orig = (el.origin || [0, 0, 0]).map((c) => c * PX_TO_METERS);
    const rotDeg = el.rotation || [0, 0, 0];
    const hasRot =
      Math.abs(rotDeg[0] || 0) > 1e-4 ||
      Math.abs(rotDeg[1] || 0) > 1e-4 ||
      Math.abs(rotDeg[2] || 0) > 1e-4;

    const transformPt = (pt) => {
      if (!hasRot) return pt;
      const rel = [pt[0] - orig[0], pt[1] - orig[1], pt[2] - orig[2]];
      const r = rotateEulerZyx(rel, rotDeg);
      return [orig[0] + r[0], orig[1] + r[1], orig[2] + r[2]];
    };

    const addFace = (faceObj, pTL, pTR, pBR, pBL, nrm) => {
      if (!faceObj || !Array.isArray(faceObj.uv) || faceObj.uv.length < 4) return;
      const u0 = faceObj.uv[0] / texW;
      const v0 = faceObj.uv[1] / texH;
      const u1 = faceObj.uv[2] / texW;
      const v1 = faceObj.uv[3] / texH;

      const baseUvs = [
        [u0, v0],
        [u1, v0],
        [u1, v1],
        [u0, v1],
      ];
      const rotSteps = ((Math.round((faceObj.rotation || 0) / 90) % 4) + 4) % 4;
      const faceUvs = [0, 1, 2, 3].map((i) => baseUvs[(i + rotSteps) % 4]);

      const tn = hasRot ? normalize3(rotateEulerZyx(nrm, rotDeg)) : nrm;
      const pts = [pTL, pTR, pBR, pBL].map(transformPt);
      const base = positions.length / 3;

      for (let i = 0; i < 4; i++) {
        const p = pts[i];
        positions.push(p[0], p[1], p[2]);
        normals.push(tn[0], tn[1], tn[2]);
        uvs.push(faceUvs[i][0], faceUvs[i][1]);
        if (p[0] < minX) minX = p[0];
        if (p[1] < minY) minY = p[1];
        if (p[2] < minZ) minZ = p[2];
        if (p[0] > maxX) maxX = p[0];
        if (p[1] > maxY) maxY = p[1];
        if (p[2] > maxZ) maxZ = p[2];
      }

      // CCW winding matching BbModel.cpp
      indices.push(base + 0, base + 3, base + 2, base + 0, base + 2, base + 1);
    };

    addFace(el.faces.north, [tx, ty, fz], [fx, ty, fz], [fx, fy, fz], [tx, fy, fz], [0, 0, -1]);
    addFace(el.faces.south, [fx, ty, tz], [tx, ty, tz], [tx, fy, tz], [fx, fy, tz], [0, 0, 1]);
    addFace(el.faces.east, [tx, ty, tz], [tx, ty, fz], [tx, fy, fz], [tx, fy, tz], [1, 0, 0]);
    addFace(el.faces.west, [fx, ty, fz], [fx, ty, tz], [fx, fy, tz], [fx, fy, fz], [-1, 0, 0]);
    addFace(el.faces.up, [fx, ty, fz], [tx, ty, fz], [tx, ty, tz], [fx, ty, tz], [0, 1, 0]);
    addFace(el.faces.down, [fx, fy, tz], [tx, fy, tz], [tx, fy, fz], [fx, fy, fz], [0, -1, 0]);
  }

  const center =
    minX < Infinity
      ? [(minX + maxX) * 0.5, (minY + maxY) * 0.5, (minZ + maxZ) * 0.5]
      : [0, 0, 0];
  const radius =
    minX < Infinity
      ? Math.max(0.12, Math.hypot(maxX - minX, maxY - minY, maxZ - minZ) * 0.5)
      : 0.25;

  return {
    positions: new Float32Array(positions),
    normals: new Float32Array(normals),
    uvs: new Float32Array(uvs),
    indices: new Uint16Array(indices),
    center,
    radius,
    cubeCount: elements.length,
  };
}

function makePerspective(fovRad, aspect, near, far) {
  const f = 1.0 / Math.tan(fovRad * 0.5);
  const nf = 1.0 / (near - far);
  return new Float32Array([
    f / aspect, 0, 0, 0,
    0, f, 0, 0,
    0, 0, (far + near) * nf, -1,
    0, 0, 2 * far * near * nf, 0,
  ]);
}

function makeLookAt(eye, target, up) {
  const zx = eye[0] - target[0];
  const zy = eye[1] - target[1];
  const zz = eye[2] - target[2];
  const zLen = Math.hypot(zx, zy, zz) || 1;
  const fz = [zx / zLen, zy / zLen, zz / zLen];

  const sx = up[1] * fz[2] - up[2] * fz[1];
  const sy = up[2] * fz[0] - up[0] * fz[2];
  const sz = up[0] * fz[1] - up[1] * fz[0];
  const sLen = Math.hypot(sx, sy, sz) || 1;
  const fs = [sx / sLen, sy / sLen, sz / sLen];

  const fu = [
    fz[1] * fs[2] - fz[2] * fs[1],
    fz[2] * fs[0] - fz[0] * fs[2],
    fz[0] * fs[1] - fz[1] * fs[0],
  ];

  return new Float32Array([
    fs[0], fu[0], fz[0], 0,
    fs[1], fu[1], fz[1], 0,
    fs[2], fu[2], fz[2], 0,
    -(fs[0] * eye[0] + fs[1] * eye[1] + fs[2] * eye[2]),
    -(fu[0] * eye[0] + fu[1] * eye[1] + fu[2] * eye[2]),
    -(fz[0] * eye[0] + fz[1] * eye[1] + fz[2] * eye[2]),
    1,
  ]);
}

function multiplyMat4(a, b) {
  const out = new Float32Array(16);
  for (let col = 0; col < 4; col++) {
    for (let row = 0; row < 4; row++) {
      out[col * 4 + row] =
        a[0 * 4 + row] * b[col * 4 + 0] +
        a[1 * 4 + row] * b[col * 4 + 1] +
        a[2 * 4 + row] * b[col * 4 + 2] +
        a[3 * 4 + row] * b[col * 4 + 3];
    }
  }
  return out;
}

const VERT_SRC = `#version 300 es
precision highp float;

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;

uniform mat4 u_ViewProj;
uniform float u_HalfLen;
uniform float u_WagAmp;
uniform float u_WagPhase;
uniform float u_FlatMode;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_Uv;

void main() {
    vec3 local = a_Pos;
    float hl = max(u_HalfLen, 0.10);
    float tailT = clamp((hl - local.z) / max(hl * 2.0, 0.08), 0.0, 1.0);
    float bendW = tailT * tailT;
    float waveK = 4.6 / hl;
    float wag = sin(u_WagPhase - local.z * waveK) * u_WagAmp * bendW;

    if (u_FlatMode > 0.5) {
        local.y += wag * 0.85;
    } else {
        local.x += wag;
    }

    v_WorldPos = local;
    v_Normal = normalize(a_Normal);
    v_Uv = a_Uv;
    gl_Position = u_ViewProj * vec4(local, 1.0);
}
`;

const FRAG_SRC = `#version 300 es
precision highp float;

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_Uv;

uniform sampler2D u_Tex;
uniform vec3 u_CameraPos;
uniform vec3 u_TintColor;
uniform float u_TimeSec;

out vec4 o_Color;

void main() {
    vec4 tex = texture(u_Tex, v_Uv);
    if (tex.a < 0.15) discard;

    vec3 n = normalize(v_Normal);
    vec3 viewDir = normalize(u_CameraPos - v_WorldPos);

    // 3-point underwater studio lighting
    vec3 keyDir = normalize(vec3(0.45, 0.85, 0.55));
    vec3 fillDir = normalize(vec3(-0.65, 0.15, -0.45));
    float keyNdl = max(dot(n, keyDir), 0.0);
    float fillNdl = max(dot(n, fillDir), 0.0);
    float hemi = clamp(n.y * 0.5 + 0.5, 0.0, 1.0);

    // Subtle sunlit underwater caustic shimmer on dorsal surfaces
    float caustic = sin(v_WorldPos.x * 24.0 + u_TimeSec * 2.4) *
                    cos(v_WorldPos.z * 22.0 - u_TimeSec * 1.9);
    caustic = max(caustic, 0.0) * smoothstep(0.15, 0.9, n.y) * 0.22;

    // Specular wet-scale sheen
    vec3 halfVec = normalize(keyDir + viewDir);
    float spec = pow(max(dot(n, halfVec), 0.0), 22.0) * 0.28;

    // Underwater rim light
    float fresnel = pow(1.0 - max(dot(n, viewDir), 0.0), 2.8) * 0.34;

    vec3 ambient = mix(u_TintColor * 0.42, vec3(0.84, 0.93, 0.98), hemi) * 0.52;
    vec3 lit = tex.rgb * (ambient + vec3(1.0, 0.98, 0.92) * (keyNdl * 0.72 + caustic) + u_TintColor * (fillNdl * 0.28));
    lit += vec3(0.88, 0.97, 1.0) * spec + u_TintColor * fresnel;

    o_Color = vec4(lit, 1.0);
}
`;

function compileShader(gl, type, src) {
  const sh = gl.createShader(type);
  gl.shaderSource(sh, src);
  gl.compileShader(sh);
  if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
    const log = gl.getShaderInfoLog(sh);
    gl.deleteShader(sh);
    throw new Error(`Shader error: ${log}`);
  }
  return sh;
}

function FishWebGLViewer({ fish, isPlaying }) {
  const canvasRef = useRef(null);
  const orbitRef = useRef({
    yaw: fish.isFlat ? 0.58 : 0.98,
    pitch: fish.isFlat ? 0.68 : 0.22,
    zoom: 1.0,
    autoSpin: true,
    dragging: false,
    lastX: 0,
    lastY: 0,
  });
  const isPlayingRef = useRef(isPlaying);
  const [status, setStatus] = useState({ loading: true, error: null, cubes: 0 });
  const [zoomPct, setZoomPct] = useState(100);

  useEffect(() => {
    isPlayingRef.current = isPlaying;
  }, [isPlaying]);

  useEffect(() => {
    orbitRef.current.yaw = fish.isFlat ? 0.58 : 0.98;
    orbitRef.current.pitch = fish.isFlat ? 0.68 : 0.22;
    orbitRef.current.zoom = 1.0;
    orbitRef.current.autoSpin = true;
    setZoomPct(100);
  }, [fish.id, fish.isFlat]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas) return undefined;

    const gl = canvas.getContext('webgl2', {
      alpha: true,
      antialias: true,
      powerPreference: 'high-performance',
    });
    if (!gl) {
      setStatus({ loading: false, error: 'เบราว์เซอร์ไม่รองรับ WebGL2', cubes: 0 });
      return undefined;
    }

    let cancelled = false;
    let rafId = 0;
    let program = null;
    let vao = null;
    let posBuf = null;
    let nrmBuf = null;
    let uvBuf = null;
    let idxBuf = null;
    let tex = null;

    setStatus({ loading: true, error: null, cubes: 0 });

    const loadAll = async () => {
      try {
        const [bbRes, img] = await Promise.all([
          fetch(fish.modelUrl).then((r) => {
            if (!r.ok) throw new Error(`โหลดโมเดลไม่สำเร็จ (${r.status})`);
            return r.json();
          }),
          new Promise((resolve, reject) => {
            const im = new Image();
            im.crossOrigin = 'anonymous';
            im.onload = () => resolve(im);
            im.onerror = () => reject(new Error('โหลดเท็กซ์เจอร์ปลาไม่สำเร็จ'));
            im.src = fish.textureUrl;
          }),
        ]);
        if (cancelled) return;

        const geom = buildBbmodelGeometry(bbRes);
        const vs = compileShader(gl, gl.VERTEX_SHADER, VERT_SRC);
        const fs = compileShader(gl, gl.FRAGMENT_SHADER, FRAG_SRC);
        program = gl.createProgram();
        gl.attachShader(program, vs);
        gl.attachShader(program, fs);
        gl.linkProgram(program);
        gl.deleteShader(vs);
        gl.deleteShader(fs);
        if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
          throw new Error(gl.getProgramInfoLog(program) || 'Program link failed');
        }

        vao = gl.createVertexArray();
        gl.bindVertexArray(vao);

        posBuf = gl.createBuffer();
        gl.bindBuffer(gl.ARRAY_BUFFER, posBuf);
        gl.bufferData(gl.ARRAY_BUFFER, geom.positions, gl.STATIC_DRAW);
        gl.enableVertexAttribArray(0);
        gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);

        nrmBuf = gl.createBuffer();
        gl.bindBuffer(gl.ARRAY_BUFFER, nrmBuf);
        gl.bufferData(gl.ARRAY_BUFFER, geom.normals, gl.STATIC_DRAW);
        gl.enableVertexAttribArray(1);
        gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 0, 0);

        uvBuf = gl.createBuffer();
        gl.bindBuffer(gl.ARRAY_BUFFER, uvBuf);
        gl.bufferData(gl.ARRAY_BUFFER, geom.uvs, gl.STATIC_DRAW);
        gl.enableVertexAttribArray(2);
        gl.vertexAttribPointer(2, 2, gl.FLOAT, false, 0, 0);

        idxBuf = gl.createBuffer();
        gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, idxBuf);
        gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, geom.indices, gl.STATIC_DRAW);

        tex = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, tex);
        gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);

        const locVP = gl.getUniformLocation(program, 'u_ViewProj');
        const locHalfLen = gl.getUniformLocation(program, 'u_HalfLen');
        const locWagAmp = gl.getUniformLocation(program, 'u_WagAmp');
        const locWagPhase = gl.getUniformLocation(program, 'u_WagPhase');
        const locFlatMode = gl.getUniformLocation(program, 'u_FlatMode');
        const locCamPos = gl.getUniformLocation(program, 'u_CameraPos');
        const locTint = gl.getUniformLocation(program, 'u_TintColor');
        const locTime = gl.getUniformLocation(program, 'u_TimeSec');
        const locTex = gl.getUniformLocation(program, 'u_Tex');

        gl.enable(gl.DEPTH_TEST);
        gl.enable(gl.CULL_FACE);
        gl.cullFace(gl.BACK);

        setStatus({ loading: false, error: null, cubes: geom.cubeCount });

        let prevNow = performance.now();
        let swimTime = 0.0;

        const render = (now) => {
          if (cancelled) return;
          const dt = Math.min(0.05, (now - prevNow) * 0.001);
          prevNow = now;

          if (isPlayingRef.current) {
            swimTime += dt;
            if (orbitRef.current.autoSpin && !orbitRef.current.dragging) {
              orbitRef.current.yaw += dt * 0.36;
            }
          }

          const dpr = Math.min(window.devicePixelRatio || 1, 2);
          const cw = Math.max(1, Math.floor(canvas.clientWidth * dpr));
          const ch = Math.max(1, Math.floor(canvas.clientHeight * dpr));
          if (canvas.width !== cw || canvas.height !== ch) {
            canvas.width = cw;
            canvas.height = ch;
          }

          gl.viewport(0, 0, cw, ch);
          gl.clearColor(0, 0, 0, 0);
          gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);

          const dist = (geom.radius * 3.05) / orbitRef.current.zoom;
          const cp = Math.cos(orbitRef.current.pitch);
          const sp = Math.sin(orbitRef.current.pitch);
          const cy = Math.cos(orbitRef.current.yaw);
          const sy = Math.sin(orbitRef.current.yaw);

          const target = geom.center;
          const eye = [
            target[0] + dist * cp * sy,
            target[1] + dist * sp,
            target[2] + dist * cp * cy,
          ];

          const proj = makePerspective(degToRad(40), cw / ch, 0.01, 50.0);
          const view = makeLookAt(eye, target, [0, 1, 0]);
          const vp = multiplyMat4(proj, view);

          gl.useProgram(program);
          gl.bindVertexArray(vao);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, tex);
          gl.uniform1i(locTex, 0);
          gl.uniformMatrix4fv(locVP, false, vp);
          gl.uniform1f(locHalfLen, fish.halfLen || 0.25);
          gl.uniform1f(locWagAmp, isPlayingRef.current ? (fish.wagAmp || 0.075) : 0.0);
          gl.uniform1f(locWagPhase, swimTime * (fish.wagFreq || 8.0));
          gl.uniform1f(locFlatMode, fish.isFlat ? 1.0 : 0.0);
          gl.uniform3fv(locCamPos, eye);
          const tint =
            fish.waterType === 'saltwater' ? [0.22, 0.56, 0.88] : [0.22, 0.72, 0.62];
          gl.uniform3fv(locTint, tint);
          gl.uniform1f(locTime, swimTime);

          gl.drawElements(gl.TRIANGLES, geom.indices.length, gl.UNSIGNED_SHORT, 0);
          rafId = requestAnimationFrame(render);
        };

        rafId = requestAnimationFrame(render);
      } catch (err) {
        if (!cancelled) {
          setStatus({ loading: false, error: err.message || 'ไม่สามารถเรนเดอร์โมเดล 3D ได้', cubes: 0 });
        }
      }
    };

    loadAll();

    return () => {
      cancelled = true;
      if (rafId) cancelAnimationFrame(rafId);
      if (tex) gl.deleteTexture(tex);
      if (posBuf) gl.deleteBuffer(posBuf);
      if (nrmBuf) gl.deleteBuffer(nrmBuf);
      if (uvBuf) gl.deleteBuffer(uvBuf);
      if (idxBuf) gl.deleteBuffer(idxBuf);
      if (vao) gl.deleteVertexArray(vao);
      if (program) gl.deleteProgram(program);
    };
  }, [fish.id, fish.modelUrl, fish.textureUrl, fish.halfLen, fish.wagAmp, fish.wagFreq, fish.isFlat, fish.waterType]);

  const handlePointerDown = (e) => {
    orbitRef.current.dragging = true;
    orbitRef.current.autoSpin = false;
    orbitRef.current.lastX = e.clientX;
    orbitRef.current.lastY = e.clientY;
    e.currentTarget.setPointerCapture(e.pointerId);
  };

  const handlePointerMove = (e) => {
    if (!orbitRef.current.dragging) return;
    const dx = e.clientX - orbitRef.current.lastX;
    const dy = e.clientY - orbitRef.current.lastY;
    orbitRef.current.lastX = e.clientX;
    orbitRef.current.lastY = e.clientY;
    orbitRef.current.yaw -= dx * 0.011;
    orbitRef.current.pitch = Math.max(-1.35, Math.min(1.35, orbitRef.current.pitch + dy * 0.01));
  };

  const handlePointerUp = () => {
    orbitRef.current.dragging = false;
  };

  const handleWheel = (e) => {
    e.preventDefault();
    const factor = e.deltaY > 0 ? 0.92 : 1.08;
    const next = Math.max(0.55, Math.min(2.2, orbitRef.current.zoom * factor));
    orbitRef.current.zoom = next;
    setZoomPct(Math.round(next * 100));
  };

  const adjustZoom = (delta) => {
    const next = Math.max(0.55, Math.min(2.2, orbitRef.current.zoom + delta));
    orbitRef.current.zoom = next;
    setZoomPct(Math.round(next * 100));
  };

  const resetCamera = () => {
    orbitRef.current.yaw = fish.isFlat ? 0.58 : 0.98;
    orbitRef.current.pitch = fish.isFlat ? 0.68 : 0.22;
    orbitRef.current.zoom = 1.0;
    orbitRef.current.autoSpin = true;
    setZoomPct(100);
  };

  const studioGradient =
    fish.waterType === 'saltwater'
      ? 'radial-gradient(circle at 50% 35%, rgba(28, 92, 160, 0.52) 0%, rgba(10, 32, 66, 0.82) 55%, rgba(6, 12, 24, 0.98) 100%)'
      : 'radial-gradient(circle at 50% 35%, rgba(28, 118, 110, 0.48) 0%, rgba(11, 46, 48, 0.82) 55%, rgba(7, 15, 18, 0.98) 100%)';

  return (
    <div
      className="relative aspect-[16/9] w-full select-none overflow-hidden"
      style={{ background: studioGradient }}
    >
      {/* Subtle underwater technical grid */}
      <div
        className="pointer-events-none absolute inset-0 opacity-20"
        style={{
          backgroundImage:
            'linear-gradient(to right, rgba(255,255,255,0.12) 1px, transparent 1px), linear-gradient(to bottom, rgba(255,255,255,0.12) 1px, transparent 1px)',
          backgroundSize: '36px 36px',
        }}
      />

      <canvas
        ref={canvasRef}
        onPointerDown={handlePointerDown}
        onPointerMove={handlePointerMove}
        onPointerUp={handlePointerUp}
        onPointerCancel={handlePointerUp}
        onWheel={handleWheel}
        className="relative z-10 h-full w-full cursor-grab active:cursor-grabbing"
      />

      {status.loading && (
        <div className="pointer-events-none absolute inset-0 z-20 flex items-center justify-center">
          <span className="font-mono-tech border border-white/20 bg-black/75 px-3 py-1.5 text-xs text-zinc-200">
            กำลังโหลดโมเดล {fish.archetype}...
          </span>
        </div>
      )}

      {status.error && (
        <div className="absolute inset-0 z-20 flex items-center justify-center bg-black/70 p-6 text-center">
          <p className="font-mono-tech text-xs text-amber-300">{status.error}</p>
        </div>
      )}

      {/* Bottom Viewport Controls */}
      <div className="absolute right-4 bottom-4 left-4 z-20 flex flex-wrap items-center justify-between gap-2">
        <div className="font-mono-tech flex items-center gap-2 border border-white/20 bg-black/75 px-3 py-1.5 text-[11px] text-zinc-300 backdrop-blur">
          <Move3d className="h-3.5 w-3.5 text-white" />
          <span>ลากเพื่อหมุน 360° · เลื่อนเมาส์เพื่อซูม ({zoomPct}%)</span>
          {status.cubes > 0 && (
            <span className="hidden border-l border-white/15 pl-2 text-zinc-400 sm:inline">
              {status.cubes} CUBES · 32×32 PX
            </span>
          )}
        </div>

        <div className="flex items-center gap-1.5">
          <button
            type="button"
            onClick={() => adjustZoom(-0.2)}
            className="flex h-8 w-8 items-center justify-center border border-white/20 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
            title="ซูมออก"
          >
            <ZoomOut className="h-3.5 w-3.5" />
          </button>
          <button
            type="button"
            onClick={() => adjustZoom(0.2)}
            className="flex h-8 w-8 items-center justify-center border border-white/20 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
            title="ซูมเข้า"
          >
            <ZoomIn className="h-3.5 w-3.5" />
          </button>
          <button
            type="button"
            onClick={resetCamera}
            className="font-mono-tech flex h-8 items-center gap-1.5 border border-white/20 bg-black/75 px-2.5 text-[11px] text-white/85 transition hover:border-white hover:bg-white hover:text-black"
            title="รีเซ็ตมุมกล้อง"
          >
            <RotateCcw className="h-3.5 w-3.5" />
            รีเซ็ต
          </button>
        </div>
      </div>
    </div>
  );
}

export default function FishModal({ fish, onClose, onPrev, onNext }) {
  const [viewMode, setViewMode] = useState('3d');
  const [isPlaying, setIsPlaying] = useState(true);

  useEffect(() => {
    if (!fish) return undefined;
    const onKeyDown = (e) => {
      if (e.key === 'Escape') onClose();
      if (e.key === 'ArrowLeft') onPrev();
      if (e.key === 'ArrowRight') onNext();
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [fish, onClose, onPrev, onNext]);

  if (!fish) return null;

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/84 p-4 backdrop-blur-md"
      onClick={onClose}
    >
      <div
        className="relative max-h-[92vh] w-full max-w-4xl overflow-y-auto border border-white/20 bg-[#0b0c10] shadow-2xl"
        onClick={(e) => e.stopPropagation()}
      >
        {/* Top Interactive Viewport Area */}
        <div className="relative">
          {viewMode === '3d' ? (
            <FishWebGLViewer fish={fish} isPlaying={isPlaying} />
          ) : (
            <div className="relative aspect-[16/9] w-full overflow-hidden bg-zinc-950">
              <img
                src={fish.image}
                alt={`${fish.name} (${fish.nameTh})`}
                className="h-full w-full object-cover"
              />
              <div className="absolute right-4 bottom-4 left-4 flex items-center justify-between">
                <span className="font-mono-tech border border-white/20 bg-black/75 px-3 py-1.5 text-[11px] text-zinc-300 backdrop-blur">
                  OPENGL 4.6 IN-GAME RENDER · --capture-fish-shots
                </span>
              </div>
            </div>
          )}

          {/* Top Bar Overlay */}
          <div className="pointer-events-none absolute top-4 right-4 left-4 z-30 flex flex-wrap items-center justify-between gap-2">
            <div className="pointer-events-auto flex items-center gap-1.5">
              <button
                type="button"
                onClick={() => setViewMode('3d')}
                className={`font-mono-tech inline-flex items-center gap-1.5 border px-3 py-1.5 text-[11px] tracking-wider uppercase backdrop-blur transition ${
                  viewMode === '3d'
                    ? 'border-white bg-white font-semibold text-black'
                    : 'border-white/25 bg-black/75 text-zinc-200 hover:border-white hover:text-white'
                }`}
              >
                <Box className="h-3.5 w-3.5" />
                โมเดล 3D
              </button>
              <button
                type="button"
                onClick={() => setViewMode('photo')}
                className={`font-mono-tech inline-flex items-center gap-1.5 border px-3 py-1.5 text-[11px] tracking-wider uppercase backdrop-blur transition ${
                  viewMode === 'photo'
                    ? 'border-white bg-white font-semibold text-black'
                    : 'border-white/25 bg-black/75 text-zinc-200 hover:border-white hover:text-white'
                }`}
              >
                <Camera className="h-3.5 w-3.5" />
                ภาพในเกม
              </button>
              {viewMode === '3d' && (
                <button
                  type="button"
                  onClick={() => setIsPlaying((p) => !p)}
                  className="font-mono-tech inline-flex items-center gap-1.5 border border-white/25 bg-black/75 px-3 py-1.5 text-[11px] text-white backdrop-blur transition hover:border-white hover:bg-white hover:text-black"
                >
                  {isPlaying ? <Pause className="h-3.5 w-3.5" /> : <Play className="h-3.5 w-3.5" />}
                  {isPlaying ? 'หยุดว่าย' : 'เล่นท่าว่าย'}
                </button>
              )}
            </div>

            <div className="pointer-events-auto flex items-center gap-2">
              <button
                type="button"
                onClick={onPrev}
                className="flex h-9 w-9 items-center justify-center border border-white/25 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
                aria-label="ปลาชนิดก่อนหน้า"
              >
                <ChevronLeft className="h-4 w-4" />
              </button>
              <button
                type="button"
                onClick={onNext}
                className="flex h-9 w-9 items-center justify-center border border-white/25 bg-black/75 text-white/85 transition hover:border-white hover:bg-white hover:text-black"
                aria-label="ปลาชนิดถัดไป"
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
        </div>

        {/* Species Details Body */}
        <div className="space-y-6 p-6 sm:p-8">
          <div className="flex flex-wrap items-start justify-between gap-4 border-b border-white/12 pb-5">
            <div>
              <div className="flex items-center gap-2">
                <span
                  className={`font-mono-tech border px-2 py-0.5 text-[10px] uppercase ${
                    fish.waterType === 'freshwater'
                      ? 'border-emerald-400/40 bg-emerald-500/15 text-emerald-300'
                      : 'border-sky-400/40 bg-sky-500/15 text-sky-300'
                  }`}
                >
                  {fish.waterLabel} · LIVE IN-GAME
                </span>
                <span className="font-mono-tech text-[11px] text-zinc-400">
                  {fish.archetype} + {fish.textureFile}
                </span>
              </div>
              <h2 className="font-display mt-2 text-3xl font-bold text-white">
                {fish.name}
                <span className="ml-3 text-xl font-normal text-zinc-300">{fish.nameTh}</span>
              </h2>
            </div>

            {/* Crisp Pixel-Art 32x32 Texture Preview Swatch */}
            <div className="flex items-center gap-3 border border-white/14 bg-black/60 p-2.5">
              <img
                src={fish.textureUrl}
                alt={`${fish.name} 32x32 UV texture`}
                className="h-12 w-12 border border-white/20 bg-zinc-950"
                style={{ imageRendering: 'pixelated' }}
              />
              <div className="font-mono-tech text-[10px] leading-relaxed text-zinc-400">
                <div className="text-zinc-200">TEXTURE ATLAS</div>
                <div>32×32 PX · NEAREST</div>
                <div>{fish.isFlat ? 'VERTICAL WAVE' : 'SPINE-WAG'}</div>
              </div>
            </div>
          </div>

          <p className="text-base leading-relaxed text-zinc-300">{fish.behavior}</p>

          {/* Telemetry Grid */}
          <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Ruler className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">ขนาดลำตัว</span>
              </div>
              <p className="font-mono-tech mt-2 text-base font-semibold text-white">
                {fish.sizeTier}
              </p>
            </div>
            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Waves className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">ความลึกขั้นต่ำ</span>
              </div>
              <p className="font-mono-tech mt-2 text-base font-semibold text-white">
                {fish.minDepth}
              </p>
            </div>
            <div className="border border-white/12 bg-white/[0.03] p-4">
              <div className="flex items-center gap-2 text-xs text-zinc-400">
                <Users className="h-4 w-4 text-white/75" />
                <span className="font-mono-tech uppercase">ขนาดฝูง (BOIDS)</span>
              </div>
              <p className="font-mono-tech mt-2 text-base font-semibold text-white">
                {fish.schoolSize}
              </p>
            </div>
          </div>

          {/* Habitats */}
          <div className="border border-white/12 bg-white/[0.02] p-4">
            <p className="font-mono-tech text-xs tracking-wider text-zinc-400 uppercase">
              ไบโอมถิ่นที่อยู่อาศัย (SPAWN HABITATS)
            </p>
            <div className="mt-3 flex flex-wrap gap-2">
              {fish.habitats.map((h) => (
                <span
                  key={h}
                  className="font-mono-tech border border-white/18 bg-black/60 px-3 py-1 text-xs text-zinc-200"
                >
                  {h}
                </span>
              ))}
            </div>
          </div>
        </div>
      </div>
    </div>
  );
}
