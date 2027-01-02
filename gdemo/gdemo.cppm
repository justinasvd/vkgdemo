// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo;

// Every interface partition has to be re-exported, [module.unit]/3
export import :api_c_str;
export import :application;
export import :bsp_file;
export import :camera;
export import :coronas;
export import :debug_ui;
export import :device;
export import :entity;
export import :fixed_timestep;
export import :fly_controller;
export import :frame_context;
export import :frame_rate;
export import :gpu_image;
export import :gpu_memory_buffer;
export import :instance;
export import :level;
export import :level_effects;
export import :level_geometry;
export import :level_mesh;
export import :level_scene;
export import :level_shaders;
export import :level_solids;
export import :mirrors;
export import :motion;
export import :noise;
export import :particles;
export import :physics;
export import :pipeline;
export import :pose;
export import :post_processing;
export import :render_graph;
export import :renderer;
export import :scene_view;
export import :shader;
export import :stage_time;
export import :swapchain;
export import :walk_controller;
export import :window;
export import :window_surface;
