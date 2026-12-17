import {strict as assert} from "node:assert";
import test from "node:test";
import {orderSpringSlots} from "../player-methods.mjs";

const entry = [
  "",
  "  %1 = alloca [16 x i8], align 16",
  "  %2 = alloca [16 x i8], align 16",
  "  %STATE = alloca [16 x i8], align 16",
  "  %3 = alloca [16 x i8], align 16",
].join("\n");

test("JP spring methods give identical scratch slots a stable order across lifters", () => {
  const method = (a,b,c) => entry + [
    "",
    "  store float %10, ptr %" + a + ", align 4",
    "  store float %11, ptr %" + b + ", align 4",
    "  %12 = load float, ptr %" + a + ", align 4",
    "  store float %12, ptr %" + c + ", align 4",
    "  store float %12, ptr %STATE, align 4",
  ].join("\n");
  for (const ir of [method(3,1,2), method(2,3,1), method(1,2,3)]) {
    assert.equal(orderSpringSlots(ir), method(1,2,3));
  }
  assert.notEqual(orderSpringSlots(method(3,3,1)), method(1,2,3));
});

test("preserve differently typed, differently aligned and non-entry allocations", () => {
  const ir = entry + "\n  %4 = alloca [4 x i32], align 16\n  %5 = alloca [16 x i8], align 4" +
    "\n  br label %next\nnext:\n  %6 = alloca [16 x i8], align 16" +
    "\n  call void @use(ptr %6, ptr %5, ptr %4, ptr %1, ptr %1.tmp)";
  assert.equal(orderSpringSlots(ir), ir);
  assert.equal(orderSpringSlots("\n  ret void"), "\n  ret void");
});
