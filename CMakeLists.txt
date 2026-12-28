# This file is part of Desktop App Toolkit,
# a set of libraries for developing nice desktop applications.
#
# For license and copyright information please follow this link:
# https://github.com/desktop-app/legal/blob/master/LEGAL

add_library(lib_ui STATIC)
add_library(desktop-app::lib_ui ALIAS lib_ui)
init_target(lib_ui)

include(cmake/generate_palette.cmake)
include(cmake/generate_styles.cmake)
include(cmake/generate_emoji.cmake)

get_filename_component(src_loc . REALPATH)

set(style_files
    ui/basic.style
    ui/layers/layers.style
    ui/widgets/widgets.style
)

generate_palette(lib_ui ui/colors.palette)
generate_styles(lib_ui ${src_loc} "${style_files}" ui/colors.palette)
generate_emoji(lib_ui emoji.txt emoji_suggestions/emoji_autocomplete.json)

set_target_properties(lib_ui PROPERTIES AUTOMOC ON)

target_precompile_headers(lib_ui PRIVATE $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${src_loc}/ui/ui_pch.h>)
nice_target_sources(lib_ui ${src_loc}
PRIVATE
    ${style_files}
    ui/colors.palette
    emoji_suggestions/emoji_autocomplete.json

    fonts/fonts.qrc
    qt_conf/win.qrc

    ui/accessible/ui_accessible_factory.cpp
    ui/accessible/ui_accessible_factory.h
    ui/accessible/ui_accessible_item.cpp
    ui/accessible/ui_accessible_item.h
    ui/accessible/ui_accessible_widget.cpp
    ui/accessible/ui_accessible_widget.h
    ui/dpr/dpr_icon.cpp
    ui/dpr/dpr_icon.h
    ui/dpr/dpr_image.h
    ui/effects/animation_value.cpp
    ui/effects/animation_value.h
    ui/effects/appear_motion.h
    ui/effects/animation_value_f.h
    ui/effects/animations.cpp
    ui/effects/animations.h
    ui/effects/cross_animation.cpp
    ui/effects/cross_animation.h
    ui/effects/cross_line.cpp
    ui/effects/cross_line.h
    ui/effects/fade_animation.cpp
    ui/effects/fade_animation.h
    ui/effects/frame_generator.cpp
    ui/effects/frame_generator.h
    ui/effects/gradient.cpp
    ui/effects/gradient.h
    ui/effects/numbers_animation.cpp
    ui/effects/numbers_animation.h
    ui/effects/panel_animation.cpp
    ui/effects/panel_animation.h
    ui/effects/path_shift_gradient.cpp
    ui/effects/path_shift_gradient.h
    ui/effects/radial_animation.cpp
    ui/effects/radial_animation.h
    ui/effects/ripple_animation.cpp
    ui/effects/ripple_animation.h
    ui/effects/round_area_with_shadow.cpp
    ui/effects/round_area_with_shadow.h
    ui/effects/show_animation.cpp
    ui/effects/show_animation.h
    ui/effects/slide_animation.cpp
    ui/effects/slide_animation.h
    ui/effects/spoiler_mess.cpp
    ui/effects/spoiler_mess.h
    ui/gl/gl_detection.cpp
    ui/gl/gl_detection.h
    ui/gl/gl_image.cpp
    ui/gl/gl_image.h
    ui/gl/gl_math.cpp
    ui/gl/gl_math.h
    ui/gl/gl_primitives.cpp
    ui/gl/gl_primitives.h
    ui/gl/gl_shader.cpp
    ui/gl/gl_shader.h
    ui/gl/gl_surface.cpp
    ui/gl/gl_surface.h
    ui/gl/gl_window.cpp
    ui/gl/gl_window.h
    ui/rhi/rhi_image.cpp
    ui/rhi/rhi_image.h
    ui/rhi/rhi_renderer.h
    ui/rhi/rhi_shader.cpp
    ui/rhi/rhi_shader.h
    ui/rhi/rhi_surface.cpp
    ui/rhi/rhi_surface.h
    ui/image/image_blur_simd.h
    ui/image/image_blur_simd_generic.h
    ui/image/image_blur_simd_neon.h
    ui/image/image_blur_simd_sse2.h
    ui/image/image_prepare.cpp
    ui/image/image_prepare.h
    ui/image/svg_safety.cpp
    ui/image/svg_safety.h
    ui/layers/box_content.cpp
    ui/layers/box_content.h
    ui/layers/box_layer_widget.cpp
    ui/layers/box_layer_widget.h
    ui/layers/generic_box.cpp
    ui/layers/generic_box.h
    ui/layers/layer_manager.cpp
    ui/layers/layer_manager.h
    ui/layers/layer_widget.cpp
    ui/layers/layer_widget.h
    ui/layers/show.cpp
    ui/layers/show.h
    ui/paint/arcs.cpp
    ui/paint/arcs.h
    ui/paint/blob.cpp
    ui/paint/blob.h
    ui/paint/blobs.cpp
    ui/paint/blobs.h
    ui/paint/blobs_linear.cpp
    ui/paint/blobs_linear.h
    ui/platform/linux/ui_font_settings_linux.cpp
    ui/platform/linux/ui_font_settings_linux.h
    ui/platform/linux/ui_refresh_ticker_linux.cpp
    ui/platform/linux/ui_window_linux.cpp
    ui/platform/linux/ui_window_linux.h
    ui/platform/linux/ui_window_title_linux.cpp
    ui/platform/linux/ui_window_title_linux.h
    ui/platform/linux/ui_utility_linux.cpp
    ui/platform/linux/ui_utility_linux.h
    ui/platform/mac/ui_window_mac.h
    ui/platform/mac/ui_window_mac.mm
    ui/platform/mac/ui_window_title_mac.h
    ui/platform/mac/ui_window_title_mac.mm
    ui/platform/mac/ui_utility_mac.h
    ui/platform/mac/ui_utility_mac.mm
    ui/platform/win/ui_refresh_ticker_win.cpp
    ui/platform/win/ui_window_shadow_win.cpp
    ui/platform/win/ui_window_shadow_win.h
    ui/platform/win/ui_window_title_win.cpp
    ui/platform/win/ui_window_title_win.h
    ui/platform/win/ui_window_win.cpp
    ui/platform/win/ui_window_win.h
    ui/platform/win/ui_windows_direct_manipulation.cpp
    ui/platform/win/ui_windows_direct_manipulation.h
    ui/platform/win/ui_windows_native_event_filter.cpp
    ui/platform/win/ui_windows_native_event_filter.h
    ui/platform/win/ui_utility_win.cpp
    ui/platform/win/ui_utility_win.h
    ui/platform/ui_platform_window_title.cpp
    ui/platform/ui_platform_window_title.h
    ui/platform/ui_platform_window.cpp
    ui/platform/ui_platform_window.h
    ui/platform/ui_platform_utility.h
    ui/style/style_core.cpp
    ui/style/style_core.h
    ui/style/style_core_color.cpp
    ui/style/style_core_color.h
    ui/style/style_core_direction.cpp
    ui/style/style_core_direction.h
    ui/style/style_core_font.cpp
    ui/style/style_core_font.h
    ui/style/style_core_icon.cpp
    ui/style/style_core_icon.h
    ui/style/style_core_palette.cpp
    ui/style/style_core_palette.h
    ui/style/style_core_scale.cpp
    ui/style/style_core_scale.h
    ui/style/style_core_types.cpp
    ui/style/style_core_types.h
    ui/style/style_palette_colorizer.cpp
    ui/style/style_palette_colorizer.h
    ui/text/custom_emoji_helper.cpp
    ui/text/custom_emoji_helper.h
    ui/text/custom_emoji_instance.cpp
    ui/text/custom_emoji_instance.h
    ui/text/custom_emoji_text_badge.cpp
    ui/text/custom_emoji_text_badge.h
    ui/text/text.cpp
    ui/text/text.h
    ui/text/text_bidi_algorithm.h
    ui/text/text_block.cpp
    ui/text/text_block.h
    ui/text/text_block_parser.cpp
    ui/text/text_block_parser.h
    ui/text/text_custom_emoji.cpp
    ui/text/text_custom_emoji.h
    ui/text/text_entity.cpp
    ui/text/text_entity.h
    ui/text/text_extended_data.cpp
    ui/text/text_extended_data.h
    ui/text/text_html_tags.cpp
    ui/text/text_html_tags.h
    ui/text/text_isolated_emoji.h
    ui/text/text_quote.cpp
    ui/text/text_quote.h
    ui/text/text_renderer.cpp
    ui/text/text_renderer.h
    ui/text/text_shaper.h
    ui/text/text_shaper_pango.cpp
    ui/text/text_shaper_qt.cpp
    ui/text/text_stack_engine.cpp
    ui/text/text_stack_engine.h
    ui/text/text_utilities.cpp
    ui/text/text_utilities.h
    ui/text/text_variant.cpp
    ui/text/text_variant.h
    ui/text/text_word.h
    ui/text/text_word_parser.cpp
    ui/text/text_word_parser.h
    ui/toast/toast.cpp
    ui/toast/toast.h
    ui/toast/toast_manager.cpp
    ui/toast/toast_manager.h
    ui/toast/toast_widget.cpp
    ui/toast/toast_widget.h
    ui/widgets/box_content_divider.cpp
    ui/widgets/box_content_divider.h
    ui/widgets/bubble_surface.h
    ui/widgets/buttons.cpp
    ui/widgets/buttons.h
    ui/widgets/checkbox.cpp
    ui/widgets/checkbox.h
    ui/widgets/dropdown_menu.cpp
    ui/widgets/dropdown_menu.h
    ui/widgets/icon_button_with_text.cpp
    ui/widgets/icon_button_with_text.h
    ui/widgets/inner_dropdown.cpp
    ui/widgets/inner_dropdown.h
    ui/widgets/fields/contents_change.cpp
    ui/widgets/fields/custom_field_object.cpp
    ui/widgets/fields/custom_field_object.h
    ui/widgets/fields/field_document.cpp
    ui/widgets/fields/field_document.h
    ui/widgets/fields/field_document_marks.cpp
    ui/widgets/fields/field_document_method.cpp
    ui/widgets/fields/field_document_replaces.cpp
    ui/widgets/fields/field_document_text.cpp
    ui/widgets/fields/field_frame.h
    ui/widgets/fields/formatting_across_blocks.cpp
    ui/widgets/fields/input_field.cpp
    ui/widgets/fields/input_field.h
    ui/widgets/fields/input_field_formats.cpp
    ui/widgets/fields/input_field_formats.h
    ui/widgets/fields/input_field_tags.cpp
    ui/widgets/fields/input_field_tags.h
    ui/widgets/fields/input_method_commit.cpp
    ui/widgets/fields/markdown_blockquotes.cpp
    ui/widgets/fields/markdown_blockquotes.h
    ui/widgets/fields/masked_input_field.cpp
    ui/widgets/fields/masked_input_field.h
    ui/widgets/fields/number_input.cpp
    ui/widgets/fields/number_input.h
    ui/widgets/fields/password_input.cpp
    ui/widgets/fields/password_input.h
    ui/widgets/fields/time_part_input.cpp
    ui/widgets/fields/time_part_input.h
    ui/widgets/labels.cpp
    ui/widgets/labels.h
    ui/widgets/menu/menu.cpp
    ui/widgets/menu/menu.h
    ui/widgets/menu/menu_action.cpp
    ui/widgets/menu/menu_action.h
    ui/widgets/menu/menu_add_action_callback.cpp
    ui/widgets/menu/menu_add_action_callback.h
    ui/widgets/menu/menu_add_action_callback_factory.cpp
    ui/widgets/menu/menu_add_action_callback_factory.h
    ui/widgets/menu/menu_common.h
    ui/widgets/menu/menu_item_base.cpp
    ui/widgets/menu/menu_item_base.h
    ui/widgets/menu/menu_multiline_action.cpp
    ui/widgets/menu/menu_multiline_action.h
    ui/widgets/menu/menu_separator.cpp
    ui/widgets/menu/menu_separator.h
    ui/widgets/menu/menu_surface.h
    ui/widgets/menu/menu_toggle.cpp
    ui/widgets/menu/menu_toggle.h
    ui/widgets/elastic_scroll.cpp
    ui/widgets/elastic_scroll.h
    ui/widgets/kinetic_scroller.cpp
    ui/widgets/kinetic_scroller.h
    ui/widgets/pill_tabs.cpp
    ui/widgets/pill_tabs.h
    ui/widgets/popup_backdrop.h
    ui/widgets/popup_menu.cpp
    ui/widgets/popup_menu.h
    ui/widgets/rp_window.cpp
    ui/widgets/rp_window.h
    ui/widgets/separate_panel.cpp
    ui/widgets/separate_panel.h
    ui/widgets/scroll_area.cpp
    ui/widgets/scroll_area.h
    ui/widgets/scroll_math.h
    ui/widgets/side_bar_button.cpp
    ui/widgets/side_bar_button.h
    ui/widgets/shadow.cpp
    ui/widgets/shadow.h
    ui/widgets/time_input.cpp
    ui/widgets/time_input.h
    ui/widgets/tooltip.cpp
    ui/widgets/tooltip.h
    ui/wrap/fade_wrap.cpp
    ui/wrap/fade_wrap.h
    ui/wrap/follow_slide_wrap.cpp
    ui/wrap/follow_slide_wrap.h
    ui/wrap/padding_wrap.cpp
    ui/wrap/padding_wrap.h
    ui/wrap/slide_wrap.cpp
    ui/wrap/slide_wrap.h
    ui/wrap/table_layout.cpp
    ui/wrap/table_layout.h
    ui/wrap/vertical_blocks.cpp
    ui/wrap/vertical_blocks.h
    ui/wrap/vertical_layout.cpp
    ui/wrap/vertical_layout.h
    ui/wrap/vertical_layout_reorder.cpp
    ui/wrap/vertical_layout_reorder.h
    ui/wrap/wrap.h
    ui/abstract_button.cpp
    ui/abstract_button.h
    ui/animated_icon.cpp
    ui/animated_icon.h
    ui/arc_angles.h
    ui/basic_click_handlers.cpp
    ui/basic_click_handlers.h
    ui/cached_special_layer_shadow_corners.cpp
    ui/cached_special_layer_shadow_corners.h
    ui/click_handler.cpp
    ui/click_handler.h
    ui/delayed_activation.cpp
    ui/delayed_activation.h
    ui/dragging_scroll_manager.cpp
    ui/dragging_scroll_manager.h
    ui/dynamic_image.h
    ui/emoji_config.cpp
    ui/emoji_config.h
    ui/focus_persister.h
    ui/inactive_press.cpp
    ui/inactive_press.h
    ui/integration.cpp
    ui/integration.h
    ui/main_queue_processor.cpp
    ui/main_queue_processor.h
    ui/painter.cpp
    ui/painter.h
    ui/ph.cpp
    ui/ph.h
    ui/qt_object_factory.h
    ui/rect.h
    ui/rect_part.h
    ui/round_rect.cpp
    ui/round_rect.h
    ui/rp_widget.cpp
    ui/rp_widget.h
    ui/screen_reader_mode.cpp
    ui/screen_reader_mode.h
    ui/ui_frame_requester.cpp
    ui/ui_frame_requester.h
    ui/ui_rpl_filter.h
    ui/ui_touch_forward.cpp
    ui/ui_touch_forward.h
    ui/ui_utility.cpp
    ui/ui_fixed.h
    ui/ui_utility.h

    ui/ui_pch.h

    emoji_suggestions/emoji_suggestions.cpp
    emoji_suggestions/emoji_suggestions.h
    emoji_suggestions/emoji_suggestions_helper.h
)

if (DESKTOP_APP_DISABLE_PRIVATE_QT_API)
    remove_target_sources(lib_ui ${src_loc}
        ui/widgets/kinetic_scroller.cpp
    )
endif()

if (DESKTOP_APP_USE_PACKAGED_FONTS)
    target_compile_definitions(lib_ui PRIVATE LIB_UI_USE_PACKAGED_FONTS)
    remove_target_sources(lib_ui ${src_loc} fonts/fonts.qrc)
endif()

if (DESKTOP_APP_USE_PANGO)
    remove_target_sources(lib_ui ${src_loc}
        ui/text/text_bidi_algorithm.h
        ui/text/text_shaper_qt.cpp
        ui/text/text_stack_engine.cpp
        ui/text/text_stack_engine.h
    )
    target_link_libraries(lib_ui PRIVATE $<LINK_ONLY:desktop-app::external_pango>)
    set_source_files_properties(${src_loc}/ui/text/text_shaper_pango.cpp
    PROPERTIES
        INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:desktop-app::external_pango,INTERFACE_INCLUDE_DIRECTORIES>"
        COMPILE_OPTIONS "$<TARGET_PROPERTY:desktop-app::external_pango,INTERFACE_COMPILE_OPTIONS>"
    )
else()
    remove_target_sources(lib_ui ${src_loc}
        ui/platform/linux/ui_font_settings_linux.cpp
        ui/platform/linux/ui_font_settings_linux.h
        ui/text/text_shaper_pango.cpp
    )
endif()

target_include_directories(lib_ui
PUBLIC
    ${src_loc}
    ${src_loc}/emoji_suggestions
)

target_link_libraries(lib_ui
PUBLIC
    desktop-app::lib_base
PRIVATE
    desktop-app::external_zlib
    desktop-app::external_jpeg
    desktop-app::external_lz4
    desktop-app::external_xxhash
)

if (WIN32 AND DESKTOP_APP_WIN7_BASELINE)
    target_compile_definitions(lib_ui PUBLIC DESKTOP_APP_QT6_ANGLE)
    target_link_libraries(lib_ui PRIVATE desktop-app::external_angle)
endif()

target_prepare_qrc(lib_ui)
