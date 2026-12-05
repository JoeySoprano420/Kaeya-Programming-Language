; KA-HX/0.3 target-neutral operation assembly -> LLVM backend
%Val = type { i64, i64 }
declare void @kya_print(ptr, i1)
declare void @kya_binary(i32, ptr, ptr, ptr)
declare i64 @kya_as_int(ptr)
declare double @kya_as_float(ptr)
declare i1 @kya_as_bool(ptr)
declare ptr @kya_as_str(ptr)
declare i64 @kya_powi(i64, i64)
declare i64 @kya_clock_ns()
declare ptr @kya_as_ptr(ptr)
declare ptr @kya_alloc(i64)
declare i64 @kya_root_scope()
declare void @kya_root_register(ptr, i32)
declare void @kya_root_end(i64)
declare i64 @kya_vacuum()
declare ptr @kya_arena_new(i64)
declare ptr @kya_arena_alloc(ptr, i64)
declare void @kya_arena_reset(ptr)
declare void @kya_arena_drop(ptr)
declare i64 @kya_arena_used(ptr)
declare i64 @kya_gc_objects()
declare i64 @kya_gc_bytes()
declare void @kya_free(ptr)
declare void @kya_guard_hit()
declare void @kya_guard_miss()
declare i64 @kya_guard_hits()
declare i64 @kya_guard_misses()
@.kya.str.0 = private unnamed_addr constant [6 x i8] c"Kaeya\00"

define i64 @kya_square(i64 %p0) {
entry:
  %v1 = call i64 @kya_root_scope()
  %slot.x = alloca i64
  store i64 0, ptr %slot.x
  store i64 %p0, ptr %slot.x
  %v2 = load i64, ptr %slot.x
  %v3 = load i64, ptr %slot.x
  %v4 = mul nsw i64 %v2, %v3
  call void @kya_root_end(i64 %v1)
  ret i64 %v4
}

define void @kya_top() {
entry:
  %v1 = call i64 @kya_root_scope()
  %slot.name = alloca ptr
  store ptr null, ptr %slot.name
  call void @kya_root_register(ptr %slot.name, i32 2)
  %v2 = getelementptr inbounds [6 x i8], ptr @.kya.str.0, i64 0, i64 0
  store ptr %v2, ptr %slot.name
  %v3 = load ptr, ptr %slot.name
  %v4 = ptrtoint ptr %v3 to i64
  %v5 = insertvalue %Val poison, i64 4, 0
  %v6 = insertvalue %Val %v5, i64 %v4, 1
  %v7 = alloca %Val
  store %Val %v6, ptr %v7
  call void @kya_print(ptr %v7, i1 true)
  %v8 = call i64 @kya_square(i64 12)
  %v9 = insertvalue %Val poison, i64 1, 0
  %v10 = insertvalue %Val %v9, i64 %v8, 1
  %v11 = alloca %Val
  store %Val %v10, ptr %v11
  call void @kya_print(ptr %v11, i1 true)
  call void @kya_root_end(i64 %v1)
  ret void
}

define i32 @main() {
entry:
  call void @kya_top()
  ret i32 0
}
