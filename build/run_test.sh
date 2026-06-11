#!/bin/sh

# single thread

# single layer exact 7 patterns #ans=12800
./pattern_matching ../case/single-layer/one_config/config_01.yaml > ./baseline/single-layer/1.log 
./pattern_matching ../case/single-layer/one_config/config_02.yaml > ./baseline/single-layer/2.log
./pattern_matching ../case/single-layer/one_config/config_03.yaml > ./baseline/single-layer/3.log
./pattern_matching ../case/single-layer/one_config/config_04.yaml > ./baseline/single-layer/4.log
./pattern_matching ../case/single-layer/one_config/config_05.yaml > ./baseline/single-layer/5.log
./pattern_matching ../case/single-layer/one_config/config_06.yaml > ./baseline/single-layer/6.log
./pattern_matching ../case/single-layer/one_config/config_07.yaml > ./baseline/single-layer/7.log
# ================================================================================================
# ================================================================================================

# 7nm asps exact multi-layer 4 case
./pattern_matching ../case/7nm-asps/config_1.yaml  > ./baseline/7nm/1.log #ans=12800
./pattern_matching ../case/7nm-asps/config_2.yaml  > ./baseline/7nm/2.log #ans=12809 exact_match:12800
./pattern_matching ../case/7nm-asps/config_3.yaml  > ./baseline/7nm/3.log #ans=12800
./pattern_matching ../case/7nm-asps/config_4.yaml  > ./baseline/7nm/4.log #ans=12800
# ================================================================================================
# ================================================================================================

# 130nm asps exact multi-layer 3 case
./pattern_matching ../case/130nm-sky-water/config_1.yaml  > ./baseline/130nm/1.log #ans=40332
./pattern_matching ../case/130nm-sky-water/config_2.yaml  > ./baseline/130nm/2.log #ans=40326
./pattern_matching ../case/130nm-sky-water/config_3.yaml  > ./baseline/130nm/3.log #ans=25476
# ================================================================================================
# ================================================================================================

# EDA elite competition 2023-S10 single-layer mirror+rotation+edge_movement
# public small 
./pattern_matching ../case/eda_2023/two_config/public_small_lib1.yaml > ./baseline/eda2023/public_small_lib1.log #ans=72
./pattern_matching ../case/eda_2023/two_config/public_small_lib2.yaml > ./baseline/eda2023/public_small_lib2.log #ans=64
./pattern_matching ../case/eda_2023/two_config/public_small_lib3.yaml > ./baseline/eda2023/public_small_lib3.log #ans=124

# public large
./pattern_matching ../case/eda_2023/two_config/public_large_lib1.yaml > ./baseline/eda2023/public_large_lib1.log #ans=85
./pattern_matching ../case/eda_2023/two_config/public_large_lib2.yaml > ./baseline/eda2023/public_large_lib2.log #ans=81
./pattern_matching ../case/eda_2023/two_config/public_large_lib3.yaml > ./baseline/eda2023/public_large_lib3.log #ans=165

# hidden
./pattern_matching ../case/eda_2023/two_config/hidden_layout_fin_lib1.yaml > ./baseline/eda2023/hidden_lib1.log #ans=115
./pattern_matching ../case/eda_2023/two_config/hidden_layout_fin_lib2.yaml > ./baseline/eda2023/hidden_lib2.log  #ans=187
./pattern_matching ../case/eda_2023/two_config/hidden_layout_fin_lib3.yaml > ./baseline/eda2023/hidden_lib3.log #ans=209
# ================================================================================================
# ================================================================================================

# EDA elite competition 2024-S4 multi-layer mirror+rotation !tips:different task with GeoFA*
# public small
./pattern_matching ../case/eda_2024/config/public_small_pattern1.yaml > ./baseline/eda2024/public_small_lib1.log
./pattern_matching ../case/eda_2024/config/public_small_pattern2.yaml > ./baseline/eda2024/public_small_lib2.log

# public large
./pattern_matching ../case/eda_2024/config/public_large_pattern1.yaml > ./baseline/eda2024/public_large_lib1.log
./pattern_matching ../case/eda_2024/config/public_large_pattern2.yaml > ./baseline/eda2024/public_large_lib2.log
./pattern_matching ../case/eda_2024/config/public_large_pattern3.yaml > ./baseline/eda2024/public_large_lib3.log

# hidden
./pattern_matching ../case/eda_2024/config/hidden_pattern1.yaml > ./baseline/eda2024/hidden_lib1.log
./pattern_matching ../case/eda_2024/config/hidden_pattern2.yaml > ./baseline/eda2024/hidden_lib2.log
./pattern_matching ../case/eda_2024/config/hidden_pattern3.yaml > ./baseline/eda2024/hidden_lib3.log