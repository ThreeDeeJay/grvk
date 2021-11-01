lfq_src = [
  'lfq.c'
]

lfq_lib = static_library('lfq', lfq_src,
  dependencies        : [],
  include_directories : [],
  override_options    : [ 'c_std=' + grvk_c_std ])

lfq_dep = declare_dependency(
  link_with           : [ lfq_lib ],
  include_directories : [ include_directories('.') ])
