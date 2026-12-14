// crosscheck.mjs -- runs the same operations as crosscheck.c with the real three.js
// and compares every number against the JSON printed by the C program.
//
//   node tests/crosscheck.mjs path/to/crosscheck-output.json
import * as THREE from 'three';
import { readFileSync } from 'node:fs';
import { makeRandom } from './web/tri_random.js';
import { Octree } from 'three/addons/math/Octree.js';
import { Capsule } from 'three/addons/math/Capsule.js';
import { RoundedBoxGeometry } from 'three/addons/geometries/RoundedBoxGeometry.js';

const out = {};
const put = (name, arr) => { out[name] = Array.from(arr, Number); };
const v3 = (v) => [v.x, v.y, v.z];
const q4 = (q) => [q.x, q.y, q.z, q.w];
const eu = (e) => [e.x, e.y, e.z];
const geo = (name, g) => {
  for (const a of ['position', 'normal', 'uv']) put(`${name}.${a}`, g.attributes[a].array);
  put(`${name}.index`, g.index ? g.index.array : []);
  put(`${name}.groups`, g.groups.flatMap((gr) => [gr.start, gr.count, gr.materialIndex]));
};

const orders = ['XYZ', 'YXZ', 'ZXY', 'ZYX', 'YZX', 'XZY'];
for (const o of orders) {
  put(`quat_from_euler_${o}`, q4(new THREE.Quaternion().setFromEuler(new THREE.Euler(0.3, -1.2, 2.1, o))));
  const q2 = new THREE.Quaternion(0.1, 0.7, -0.3, 0.5).normalize();
  put(`euler_from_quat_${o}`, eu(new THREE.Euler().setFromQuaternion(q2, o)));
}

const q = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(1, 2, 3).normalize(), 0.8);
const m = new THREE.Matrix4().compose(new THREE.Vector3(1, -2, 3), q, new THREE.Vector3(2, 0.5, 1.5));
put('mat4_compose', m.elements);
put('mat4_invert', m.clone().invert().elements);
put('mat4_determinant', [m.determinant()]);
{
  const p = new THREE.Vector3(), r = new THREE.Quaternion(), s = new THREE.Vector3();
  m.decompose(p, r, s);
  put('mat4_decompose_position', v3(p));
  put('mat4_decompose_quaternion', q4(r));
  put('mat4_decompose_scale', v3(s));
}
put('mat4_multiply', new THREE.Matrix4().multiplyMatrices(new THREE.Matrix4().makeRotationX(0.4), new THREE.Matrix4().makeRotationY(-0.9)).elements);
put('mat4_look_at', new THREE.Matrix4().lookAt(new THREE.Vector3(1, 2, 3), new THREE.Vector3(-1, 0.5, 0), new THREE.Vector3(0, 1, 0)).elements);
const axis = new THREE.Matrix4().makeRotationAxis(new THREE.Vector3(-1, 1, 0.5).normalize(), 1.1);
put('mat4_rotation_axis', axis.elements);
put('vec3_apply_matrix4', v3(new THREE.Vector3(0.5, -1, 2).applyMatrix4(m)));
put('vec3_apply_quaternion', v3(new THREE.Vector3(0.5, -1, 2).applyQuaternion(q)));
put('mat3_normal_matrix', new THREE.Matrix3().getNormalMatrix(m).elements);
const qa = new THREE.Quaternion().setFromEuler(new THREE.Euler(0.1, 0.2, 0.3));
const qb = new THREE.Quaternion().setFromEuler(new THREE.Euler(-1, 2, 0.5));
put('quat_slerp', q4(qa.clone().slerp(qb, 0.35)));
put('quat_multiply', q4(qa.clone().multiply(qb)));
put('quat_from_rotation_matrix', q4(new THREE.Quaternion().setFromRotationMatrix(axis)));

const pc = new THREE.PerspectiveCamera(75, 1.6, 0.1, 1000);
put('perspective_projection', pc.projectionMatrix.elements);
pc.zoom = 2; pc.fov = 40; pc.updateProjectionMatrix();
put('perspective_projection_zoom', pc.projectionMatrix.elements);
put('orthographic_projection', new THREE.OrthographicCamera(-4, 4, 3, -3, 0.5, 50).projectionMatrix.elements);

const scene = new THREE.Scene();
const parent = new THREE.Group();
parent.position.set(1, 2, 3);
parent.rotation.set(0.2, 0.4, -0.6);
parent.scale.set(1, 2, 0.5);
scene.add(parent);
const child = new THREE.Object3D();
child.position.set(-1, 0.5, 2);
child.rotation.set(1.0, -0.3, 0.25, 'YXZ');
parent.add(child);
scene.updateMatrixWorld();
put('child_matrix_world', child.matrixWorld.elements);
put('child_world_position', v3(child.getWorldPosition(new THREE.Vector3())));
put('child_world_direction', v3(child.getWorldDirection(new THREE.Vector3())));

const qobj = new THREE.Object3D();
qobj.quaternion.setFromAxisAngle(new THREE.Vector3(0, 1, 0), 0.7);
qobj.updateMatrix();
put('quaternion_set_matrix', qobj.matrix.elements);
put('quaternion_set_rotation', eu(qobj.rotation));

const cam = new THREE.PerspectiveCamera(50, 1, 0.1, 100);
cam.position.set(3, 4, 5);
cam.lookAt(0, 1, 0);
put('camera_look_at_quaternion', q4(cam.quaternion));
cam.updateMatrixWorld();
put('camera_matrix_world_inverse', cam.matrixWorldInverse.elements);
put('camera_world_direction', v3(cam.getWorldDirection(new THREE.Vector3())));
const looker = new THREE.Object3D();
looker.position.set(0.5, 0, 1);
parent.add(looker);
looker.lookAt(2, -1, 4);
put('object_look_at_in_parent', q4(looker.quaternion));

const rot = new THREE.Object3D();
rot.rotateX(0.5);
rot.rotateY(-0.25);
rot.translateOnAxis(new THREE.Vector3(0, 0, 1), 2);
put('rotate_xy_quaternion', q4(rot.quaternion));
put('rotate_xy_rotation', eu(rot.rotation));
put('translate_on_axis', v3(rot.position));

put('directional_light_default_position', v3(new THREE.DirectionalLight(0xffffff, 1).position));

geo('box', new THREE.BoxGeometry(1, 2, 3, 2, 3, 4));
geo('sphere', new THREE.SphereGeometry(1.5, 8, 6));
geo('sphere_partial', new THREE.SphereGeometry(1, 5, 4, 0.3, 4.0, 0.5, 1.5));
geo('plane', new THREE.PlaneGeometry(2, 3, 2, 3));
const f = Math.fround;
geo('cylinder', new THREE.CylinderGeometry(0.5, 1.25, 2, 7, 3, false, 0, f(2 * Math.PI)));
geo('cylinder_partial', new THREE.CylinderGeometry(1, 0.75, 1.5, 5, 2, false, 0.5, 2.5));
geo('cylinder_open', new THREE.CylinderGeometry(1, 1, 1, 6, 1, true, 0, f(2 * Math.PI)));
geo('cone', new THREE.ConeGeometry(1.5, 2.5, 9, 2, false, 0, f(2 * Math.PI)));
geo('circle', new THREE.CircleGeometry(2, 10, 0.25, 4.5));
geo('ring', new THREE.RingGeometry(0.5, 1.75, 9, 3, 0, f(2 * Math.PI)));
geo('lathe', new THREE.LatheGeometry([[0, -1], [0.75, -0.5], [1, 0.25], [0.5, 1], [0.25, 1.5]].map(([x, y]) => new THREE.Vector2(x, y)), 11, 0.25, 5.5));
geo('lathe_default', new THREE.LatheGeometry(undefined, 12, 0, f(2 * Math.PI)));
geo('capsule', new THREE.CapsuleGeometry(0.5, 1.5, 4, 8, 2));
{
  const shape = new THREE.Shape();
  shape.moveTo(0, 0);
  shape.lineTo(4, 0);
  shape.quadraticCurveTo(5, 1, 4, 2);
  shape.bezierCurveTo(3.5, 3, 2, 3.5, 1.5, 3);
  shape.splineThru([new THREE.Vector2(0.75, 2.5), new THREE.Vector2(0.25, 1.5)]);
  shape.lineTo(0, 0);
  const hole = new THREE.Path();
  hole.absarc(2, 1.25, 0.5, 0, 2 * Math.PI, true);
  shape.holes.push(hole);
  const hole2 = new THREE.Path();
  hole2.absellipse(3.25, 1, 0.25, 0.5, 0, 2 * Math.PI, false, 0.3);
  shape.holes.push(hole2);
  put('shape_points', shape.getPoints(6).flatMap((p) => [p.x, p.y]));
  put('shape_spaced_points', shape.getSpacedPoints(17).flatMap((p) => [p.x, p.y]));
  put('shape_length', [shape.getLength()]);
  geo('shape_geometry', new THREE.ShapeGeometry(shape, 6));
  geo('shape_geometry_default', new THREE.ShapeGeometry());
  const eo = { curveSegments: 5, steps: 2, depth: 1.5, bevelSegments: 2, bevelThickness: 0.25, bevelSize: 0.125 };
  geo('extrude_bevel', new THREE.ExtrudeGeometry(shape, eo));
  geo('extrude_flat', new THREE.ExtrudeGeometry(shape, { ...eo, bevelEnabled: false }));
  geo('extrude_default', new THREE.ExtrudeGeometry());
  const star = new THREE.Shape();
  for (let i = 0; i < 120; i++) {
    const a = i / 120 * 2 * Math.PI, r = (i % 2) ? 1.0 : 2.0 + 0.25 * Math.sin(a * 7);
    if (i === 0) star.moveTo(r * Math.cos(a), r * Math.sin(a)); else star.lineTo(r * Math.cos(a), r * Math.sin(a));
  }
  const sh = new THREE.Path();
  sh.absarc(0.1, 0.05, 0.4, 0, 2 * Math.PI, false);
  star.holes.push(sh);
  geo('shape_star', new THREE.ShapeGeometry(star, 12));
  geo('shape_multi', new THREE.ShapeGeometry([star, shape], 4));
}
geo('icosahedron0', new THREE.IcosahedronGeometry(1.5, 0));
geo('icosahedron5', new THREE.IcosahedronGeometry(f(0.2), 5));
geo('octahedron2', new THREE.OctahedronGeometry(1, 2));
geo('tetrahedron1', new THREE.TetrahedronGeometry(2, 1));
geo('dodecahedron0', new THREE.DodecahedronGeometry(1, 0));
geo('dodecahedron1', new THREE.DodecahedronGeometry(0.5, 1));
{
  const world = new THREE.Group();
  const floor = new THREE.Mesh(new THREE.BoxGeometry(20, 1, 20));
  floor.position.set(0, -0.5, 0);
  world.add(floor);
  const ramp = new THREE.Mesh(new THREE.BoxGeometry(4, 0.5, 6, 2, 1, 3));
  ramp.position.set(3, 0.5, -2);
  ramp.rotation.x = f(0.4);
  world.add(ramp);
  const ball = new THREE.Mesh(new THREE.IcosahedronGeometry(1.5, 2));
  ball.position.set(-3, 1, 1);
  world.add(ball);
  const octree = new Octree().fromGraphNode(world);
  put('octree_box', [...v3(octree.box.min), ...v3(octree.box.max)]);
  const res = [];
  const V = (x, y, z) => new THREE.Vector3(f(x), f(y), f(z));
  const push = (r) => { if (r) res.push(1, r.normal.x, r.normal.y, r.normal.z, r.depth); else res.push(0, 0, 0, 0, 0); };
  for (const c of [new Capsule(V(0, 0.2, 0), V(0, 1, 0), f(0.35)), new Capsule(V(3.3, 0.6, -1.7), V(3.3, 1.5, -1.7), f(0.35)),
    new Capsule(V(-1.6, 0.5, 1), V(-1.6, 1.4, 1), f(0.35)), new Capsule(V(5, 5, 5), V(5, 6, 5), f(0.35))]) push(octree.capsuleIntersect(c));
  for (const sp of [new THREE.Sphere(V(-3, 2.4, 1), f(0.2)), new THREE.Sphere(V(1, 0.1, 1), f(0.2)), new THREE.Sphere(V(0, 3, 0), f(0.2))]) push(octree.sphereIntersect(sp));
  push(octree.boxIntersect(new THREE.Box3(V(-0.5, -0.2, -0.5), V(0.5, 0.8, 0.5))));
  const rr = octree.rayIntersect(new THREE.Ray(V(-3, 10, 1.2), V(0, -1, 0)));
  res.push(rr ? 1 : 0, rr.distance, rr.position.x, rr.position.y, rr.position.z);
  put('octree_queries', res);
}
geo('rounded_box', new RoundedBoxGeometry(2, 1.5, 1, 2, 0.25));
geo('rounded_box_big_radius', new RoundedBoxGeometry(1, 3, 2, 3, 2));

{
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.BufferAttribute(new Float32Array([0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 1]), 3));
  g.setIndex([0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 4, 2]);
  g.computeVertexNormals();
  put('compute_vertex_normals', g.attributes.normal.array);
}

const col = (c) => [c.r, c.g, c.b];
put('color_hex', col(new THREE.Color(0x3a7fd5)));
put('color_hex_dark', col(new THREE.Color(0x020304)));
put('color_hsl', col(new THREE.Color().setHSL(0.61, 0.7, 0.45)));
put('color_get_hex', [new THREE.Color(0x3a7fd5).getHex()]);

{
  Math.random = makeRandom(7);
  const seq = [];
  for (let i = 0; i < 5; i++) seq.push(Math.random());
  seq.push(THREE.MathUtils.randFloat(-3, 5));
  seq.push(THREE.MathUtils.randFloatSpread(10));
  seq.push(THREE.MathUtils.randInt(1, 6));
  put('random_sequence', seq);
  put('quaternion_random', q4(new THREE.Quaternion().random()));
}

const geoNoGroups = (name, g) => {
  for (const a of ['position', 'normal', 'uv']) put(`${name}.${a}`, g.attributes[a].array);
  put(`${name}.index`, g.index ? g.index.array : []);
  put(`${name}.groups`, []);
};
geoNoGroups('torus_knot', new THREE.TorusKnotGeometry(10, 3, 64, 8, 2, 3));
geoNoGroups('torus', new THREE.TorusGeometry(2, 0.5, 6, 10, 5.0));
{
  const g = new THREE.BoxGeometry(1, 1, 1, 1, 1, 1);
  g.rotateX(0.4); g.scale(2, 1, 0.5); g.translate(3, -1, 2); g.center();
  put('geometry_transforms.position', g.attributes.position.array);
  put('geometry_transforms.normal', g.attributes.normal.array);
}
{
  const json = JSON.parse(readFileSync(new URL('../assets/models/json/suzanne_buffergeometry.json', import.meta.url), 'utf8'));
  const g = new THREE.BufferGeometryLoader().parse(json);
  put('loader_suzanne.position', g.attributes.position.array);
  put('loader_suzanne.index', g.index.array);
  g.computeVertexNormals();
  put('loader_suzanne.normal', g.attributes.normal.array);
}
{
  const mesh = new THREE.InstancedMesh(new THREE.BufferGeometry(), undefined, 3);
  const m4 = new THREE.Matrix4().compose(new THREE.Vector3(1, 2, 3), new THREE.Quaternion().setFromEuler(new THREE.Euler(0.1, 0.2, 0.3)), new THREE.Vector3(2, 2, 2));
  mesh.setMatrixAt(1, m4);
  mesh.setColorAt(2, new THREE.Color(0x336699));
  put('instanced_matrix', mesh.instanceMatrix.array);
  put('instanced_color', mesh.instanceColor.array);
  const o = new THREE.Object3D();
  o.position.set(1, 0, 0);
  o.applyMatrix4(m4);
  put('apply_matrix4_position', v3(o.position));
  put('apply_matrix4_quaternion', q4(o.quaternion));
  put('apply_matrix4_scale', v3(o.scale));
  const spot = new THREE.SpotLight(0xffffff, 2);
  put('spot_light_defaults', [spot.position.x, spot.position.y, spot.position.z, spot.shadow.mapSize.x, spot.shadow.camera.fov, spot.shadow.bias]);
}
{
  const dl = new THREE.DirectionalLight(0xffffff, 3);
  const oc = dl.shadow.camera;
  oc.near = 1; oc.far = 10; oc.left = -15; oc.right = 15; oc.top = 15; oc.bottom = -15;
  oc.updateProjectionMatrix();
  const ho = new THREE.CameraHelper(oc);
  put('camera_helper_ortho_position', Array.from(ho.geometry.attributes.position.array));
  put('camera_helper_color', Array.from(ho.geometry.attributes.color.array));
  const hp = new THREE.CameraHelper(new THREE.PerspectiveCamera(36, 1, 8, 30));
  put('camera_helper_persp_position', Array.from(hp.geometry.attributes.position.array));
  const timer = new THREE.Timer();
  timer._startTime = 0;
  const t = [];
  for (const ts of [16.6667, 50, 1000]) { timer.update(ts); t.push(timer.getDelta(), timer.getElapsed()); }
  put('timer', t);
  const bg = new THREE.Group();
  bg.position.set(1, -2, 0.5); bg.rotation.set(0.3, 0.7, -0.2); bg.scale.set(2, 1, 0.5);
  const bm1 = new THREE.Mesh(new THREE.BoxGeometry(1, 2, 3));
  bm1.position.set(0.5, 0, -1); bm1.rotation.set(0, 0.4, 0);
  const bm2 = new THREE.Mesh(new THREE.SphereGeometry(0.75, 8, 6));
  bm2.position.set(-2, 1, 0);
  bg.add(bm1, bm2);
  const bb = new THREE.Box3().setFromObject(bg);
  const bs = bb.getSize(new THREE.Vector3()), bc = bb.getCenter(new THREE.Vector3());
  const bmat = new THREE.Matrix4().makeRotationY(0.9); bmat.elements[12] = 3;
  const bb2 = bb.clone().applyMatrix4(bmat);
  put('box3_set_from_object', [...bb.min.toArray(), ...bb.max.toArray(), ...bs.toArray(), ...bc.toArray(), ...bb2.min.toArray(), ...bb2.max.toArray()]);
  {
    const aroot = new THREE.Group();
    const anode = new THREE.Object3D(); anode.name = 'a';
    const bnode = new THREE.Bone(); bnode.name = 'b';
    aroot.add(anode); anode.add(bnode);
    const t3 = [0, 0.5, 1], t2 = [0, 1], t4 = [0, 0.2, 0.5, 0.8];
    const walk = new THREE.AnimationClip('walk', undefined, [
      new THREE.VectorKeyframeTrack('a.position', t3, [0, 0, 0, 1, 2, 0, 2, 0, -1]),
      new THREE.QuaternionKeyframeTrack('a.quaternion', t2, [0, 0, 0, 1, 0, 0.7071068, 0, 0.7071068]),
      new THREE.VectorKeyframeTrack('b.scale', t3, [1, 1, 1, 2, 2, 2, 1, 3, 1], THREE.InterpolateDiscrete)]);
    const run = new THREE.AnimationClip('run', undefined, [
      new THREE.VectorKeyframeTrack('a.position', t4, [5, 0, 0, 4, 1, 0, 3, 0, 1, 5, 0, 0]),
      new THREE.QuaternionKeyframeTrack('a.quaternion', t2, [0.7071068, 0, 0, 0.7071068, 0, 0, 0.7071068, 0.7071068])]);
    const once = new THREE.AnimationClip('once', undefined, [new THREE.VectorKeyframeTrack('b.position', t2, [0, 3, 0, 0, 5, 0])]);
    const amixer = new THREE.AnimationMixer(aroot);
    const wa = amixer.clipAction(walk), ra = amixer.clipAction(run), oa = amixer.clipAction(once);
    wa.setEffectiveWeight(0.75); ra.setEffectiveWeight(0.25);
    wa.play(); ra.play();
    oa.setLoop(THREE.LoopOnce, 1); oa.clampWhenFinished = true; oa.play();
    let loops = 0;
    amixer.addEventListener('loop', () => loops++);
    amixer.addEventListener('finished', () => loops++);
    const out = [];
    for (let step = 0; step < 30; step++) {
      if (step === 6) { ra.setEffectiveWeight(1); ra.time = 0; wa.crossFadeTo(ra, 0.6, true); }
      amixer.update(step < 6 ? 0.1 : 0.07);
      out.push(...anode.position.toArray(), ...anode.quaternion.toArray(), bnode.scale.y, bnode.position.y,
        wa.getEffectiveWeight(), ra.getEffectiveTimeScale(), Math.fround(wa.time) + Math.fround(ra.time), loops);
    }
    put('animation_mixer', out);
    {
      const opt = new THREE.VectorKeyframeTrack('a.position', [0, 0.1, 0.2, 0.3, 0.4, 0.5], [1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3]).optimize();
      put('keyframe_track_optimize', [opt.times.length, ...opt.times, ...opt.values]);
    }
    aroot.updateMatrixWorld(true);
    const inv = new THREE.Matrix4(); inv.elements[12] = -1; inv.elements[13] = 0.5;
    const skel = new THREE.Skeleton([bnode], [inv]);
    skel.update();
    put('skeleton_bone_matrices', Array.from(skel.boneMatrices));
  }
  {
    const t = new THREE.DataTexture(new Uint8Array(4), 1, 1);
    t.offset.set(0.1, 0.25); t.repeat.set(2, 3); t.rotation = 0.3; t.center.set(0.5, 0.5);
    t.updateMatrix();
    put('texture_uv_matrix', Array.from(t.matrix.elements));
    const c = t.clone();
    c.rotation = -1.2; c.center.set(0.2, 0.9); c.repeat.set(-1, 0.5);
    c.updateMatrix();
    put('texture_uv_matrix_clone', Array.from(c.matrix.elements));
  }
}

// ---- compare ----
const c = JSON.parse(readFileSync(process.argv[2], 'utf8'));
const TOL = 2e-4; // float32 (C) vs float64 (JS)
let failures = 0, checks = 0, values = 0;
for (const [name, expected] of Object.entries(out)) {
  checks++;
  const actual = c[name];
  if (!actual) { console.log(`MISSING ${name}`); failures++; continue; }
  if (actual.length !== expected.length) {
    console.log(`FAIL ${name}: length ${actual.length} != three.js ${expected.length}`);
    failures++;
    continue;
  }
  let worst = 0, at = -1;
  for (let i = 0; i < expected.length; i++) {
    const d = Math.abs(actual[i] - expected[i]) / Math.max(1, Math.abs(expected[i]));
    if (d > worst) { worst = d; at = i; }
  }
  values += expected.length;
  if (worst > TOL) {
    console.log(`FAIL ${name}: [${at}] trident ${actual[at]} vs three.js ${expected[at]}`);
    failures++;
  }
}
for (const name of Object.keys(c)) if (!(name in out)) console.log(`note: ${name} has no three.js counterpart`);
console.log(`${checks - failures}/${checks} checks match three.js r${THREE.REVISION} (${values} numbers compared)`);
process.exit(failures ? 1 : 0);
