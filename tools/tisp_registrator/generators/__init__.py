"""The operator generators: operator_generator is the single entry point.
It uses spec/ for the Operator Spec model, checks and vocabulary,
and kernel_generator/ for the two generators that both consume the Operator Spec:
  master_json_generator  — operator spec → master JSON descriptor
  tisp_kernel_generator  — operator spec → kernel spec → .hpp/.cpp/.mak/.overview
Imports flow: operator_generator -> kernel_generator/ -> spec/."""
