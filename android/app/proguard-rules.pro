# Keep XZ for Java option classes and public Media3 session entrypoints under R8 minification.
-keep class org.tukaani.xz.** { *; }
-dontwarn java.lang.management.**
